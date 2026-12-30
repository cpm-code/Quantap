import Foundation
@testable import Quantap
import Testing

private final class FakeClock: @unchecked Sendable {
    private let lock = NSLock()
    private var current: ContinuousClock.Instant
    private(set) var sleeps: [Duration] = []

    init(start: ContinuousClock.Instant = .now) {
        current = start
    }

    func now() -> ContinuousClock.Instant {
        lock.withLock { current }
    }

    func sleep(_ duration: Duration) {
        lock.withLock {
            sleeps.append(duration)
            current = current.advanced(by: duration)
        }
    }

    func recordedSleeps() -> [Duration] {
        lock.withLock { sleeps }
    }
}

private final class CallCounter: @unchecked Sendable {
    private let lock = NSLock()
    private(set) var value = 0

    func next() -> Int {
        lock.withLock {
            value += 1
            return value
        }
    }
}

struct MusicBrainzRateLimiterTests {
    private static let sampleRequest = URLRequest(url: URL(string: "https://musicbrainz.org/ws/2/recording?fmt=json")!)

    @Test func enforcesMinimumSpacingBetweenSequentialRequests() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { clock.sleep($0) }
        )
        let ok = MusicInsightHTTP(status: 200, body: Data("{}".utf8))

        let first = await limiter.fetch(Self.sampleRequest) { _ in ok }
        let second = await limiter.fetch(Self.sampleRequest) { _ in ok }
        let third = await limiter.fetch(Self.sampleRequest) { _ in ok }

        #expect(first.status == 200)
        #expect(second.status == 200)
        #expect(third.status == 200)
        #expect(clock.recordedSleeps() == [.seconds(1), .seconds(1)])
    }

    @Test func retryAfterParserRespectsNumericCapAndFallback() {
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "3") == 3.0)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: " 2.5 ") == 2.5)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "0") == 0.0)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "25") == 10.0)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "-1", defaultSeconds: 1.5) == 1.5)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "invalid", defaultSeconds: 1.2) == 1.2)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: "nan", defaultSeconds: 1.0) == 1.0)
        #expect(MusicBrainzRateLimiter.retryAfterSeconds(from: nil, defaultSeconds: 1.0) == 1.0)
    }

    @Test func retriesOnceOn503RespectingRetryAfter() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { clock.sleep($0) }
        )
        let calls = CallCounter()

        let result = await limiter.fetch(
            Self.sampleRequest,
            retryAfter: { _ in "3" },
            via: { _ in
                if calls.next() == 1 {
                    return MusicInsightHTTP(status: 503, body: Data())
                }
                return MusicInsightHTTP(status: 200, body: Data("ok".utf8))
            }
        )

        #expect(result.status == 200)
        #expect(calls.value == 2)
        #expect(clock.recordedSleeps() == [.seconds(3)])
    }

    @Test func retriesOnceOn429UsingDefaultRetryAfterProperty() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { clock.sleep($0) }
        )
        let calls = CallCounter()

        let result = await limiter.fetch(Self.sampleRequest) { _ in
            if calls.next() == 1 {
                return MusicInsightHTTP(status: 429, body: Data(), retryAfter: "4")
            }
            return MusicInsightHTTP(status: 200, body: Data("ok".utf8))
        }

        #expect(result.status == 200)
        #expect(calls.value == 2)
        #expect(clock.recordedSleeps() == [.seconds(4)])
    }

    @Test func caps503RetryAfterAtTenSecondsAndStopsAfterSingleRetry() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { clock.sleep($0) }
        )
        let calls = CallCounter()

        let result = await limiter.fetch(
            Self.sampleRequest,
            retryAfter: { _ in "60" },
            via: { _ in
                _ = calls.next()
                return MusicInsightHTTP(status: 503, body: Data())
            }
        )

        #expect(result.status == 503)
        #expect(calls.value == 2)
        #expect(clock.recordedSleeps() == [.seconds(10)])
    }

    @Test func cancelledTaskSkipsTransport() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { clock.sleep($0) }
        )
        let calls = CallCounter()

        let task = Task {
            await limiter.fetch(Self.sampleRequest) { _ in
                _ = calls.next()
                return MusicInsightHTTP(status: 200, body: Data())
            }
        }
        task.cancel()
        let result = await task.value

        #expect(result == .failed)
        #expect(calls.value == 0)
    }

    @Test func concurrent503RetriesSerializeThroughSharedSlot() async {
        let clock = FakeClock()
        let limiter = MusicBrainzRateLimiter(
            minSpacingSeconds: 1.0,
            now: { clock.now() },
            sleep: { duration in
                clock.sleep(duration)
                await Task.yield()
            }
        )
        let calls = CallCounter()

        let results = await withTaskGroup(of: Int.self) { group in
            for _ in 0..<2 {
                group.addTask {
                    let attempt = CallCounter()
                    let resp = await limiter.fetch(Self.sampleRequest) { _ in
                        _ = calls.next()
                        if attempt.next() == 1 {
                            await Task.yield()
                            return MusicInsightHTTP(status: 503, body: Data(), retryAfter: "3")
                        }
                        return MusicInsightHTTP(status: 200, body: Data("ok".utf8))
                    }
                    return resp.status
                }
            }
            var out: [Int] = []
            for await status in group {
                out.append(status)
            }
            return out
        }

        #expect(results == [200, 200])
        #expect(calls.value == 4)
        // Both retries acquire serialized slots rather than bursting simultaneously after a single Retry-After sleep.
        let sleeps = clock.recordedSleeps()
        #expect(sleeps.count >= 3)
        let total = sleeps.reduce(.zero) { $0 + $1 }
        #expect(total >= .seconds(4))
    }

    @Test func detectsMusicBrainzHosts() {
        #expect(MusicBrainzRateLimiter.isMusicBrainzURL(URL(string: "https://musicbrainz.org/ws/2/recording")))
        #expect(MusicBrainzRateLimiter.isMusicBrainzURL(URL(string: "https://beta.musicbrainz.org/ws/2/work")))
        #expect(!MusicBrainzRateLimiter.isMusicBrainzURL(URL(string: "https://itunes.apple.com/search")))
        #expect(!MusicBrainzRateLimiter.isMusicBrainzURL(URL(string: "https://notmusicbrainz.org/ws/2")))
        #expect(!MusicBrainzRateLimiter.isMusicBrainzURL(nil))
    }
}
