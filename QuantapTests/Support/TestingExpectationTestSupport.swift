import Foundation
import Testing

/// Stand-in for XCTest expectations so callback-style tests can run under Swift Testing only.
/// `fulfill()` is synchronous, like `XCTestExpectation.fulfill()`, so a callback that fulfills
/// and returns is visible to a waiter straight away.
///
/// Like an expectation from `XCTestCase.expectation(description:)`, fulfilling more often than
/// `expectedFulfillmentCount` records an issue. Over-fulfillments seen before or during
/// `testingWait` are recorded there, on the test's task, so they are attributed to the test.
final class TestingExpectation: @unchecked Sendable {
    let description: String
    private let lock = NSLock()
    private var expected: Int
    private var fulfilledCount = 0
    private var done = false
    private var waiters: [Waiter] = []
    private var overFulfillments: [SourceLocation] = []
    private var waitReturned = false
    private var waitStarted = false

    private final class Waiter: @unchecked Sendable {
        private let lock = NSLock()
        private var continuation: CheckedContinuation<Bool, Never>?

        init(_ continuation: CheckedContinuation<Bool, Never>) {
            self.continuation = continuation
        }

        func resume(_ fulfilled: Bool) {
            lock.lock()
            let cont = continuation
            continuation = nil
            lock.unlock()
            cont?.resume(returning: fulfilled)
        }
    }

    init(description: String, count: Int = 1) {
        precondition(count > 0, "fulfillment count must be greater than 0")
        self.description = description
        expected = count
    }

    /// Times `fulfill()` must be called, as `XCTestExpectation.expectedFulfillmentCount`.
    /// Set it before waiting.
    var expectedFulfillmentCount: Int {
        get {
            lock.lock()
            defer { lock.unlock() }
            return expected
        }
        set {
            precondition(newValue > 0, "fulfillment count must be greater than 0")
            lock.lock()
            precondition(!waitStarted, "cannot set expectedFulfillmentCount after waiting on it")
            expected = newValue
            let becameDone = !done && fulfilledCount >= expected
            if becameDone {
                done = true
            }
            let ready = becameDone ? waiters : []
            if becameDone {
                waiters.removeAll()
            }
            lock.unlock()
            for waiter in ready {
                waiter.resume(true)
            }
        }
    }

    var isFulfilled: Bool {
        lock.lock()
        defer { lock.unlock() }
        return done
    }

    func fulfill(sourceLocation: SourceLocation = #_sourceLocation) {
        lock.lock()
        fulfilledCount += 1
        var ready: [Waiter] = []
        if fulfilledCount == expected {
            done = true
            ready = waiters
            waiters.removeAll()
        }
        let overFulfilled = fulfilledCount > expected
        let reportLate = overFulfilled && waitReturned
        if overFulfilled, !waitReturned {
            overFulfillments.append(sourceLocation)
        }
        lock.unlock()
        for waiter in ready {
            waiter.resume(true)
        }
        if reportLate {
            Issue.record(overFulfillComment, sourceLocation: sourceLocation)
        }
    }

    /// Called by `testingWait` after it stops waiting on this expectation, on the test's task.
    fileprivate func finishWaiting() {
        lock.lock()
        waitReturned = true
        let pending = overFulfillments
        overFulfillments.removeAll()
        lock.unlock()
        for location in pending {
            Issue.record(overFulfillComment, sourceLocation: location)
        }
    }

    private var overFulfillComment: Comment {
        "over-fulfilled expectation \"\(description)\": fulfilled more than \(expectedFulfillmentCount) time(s)"
    }

    private func markWaitStarted() -> Bool {
        lock.lock()
        defer { lock.unlock() }
        waitStarted = true
        return done
    }

    fileprivate func wait(until deadline: DispatchTime) async -> Bool {
        if markWaitStarted() {
            return true
        }
        return await withCheckedContinuation { (cont: CheckedContinuation<Bool, Never>) in
            let waiter = Waiter(cont)
            lock.lock()
            if done {
                lock.unlock()
                waiter.resume(true)
                return
            }
            waitStarted = true
            waiters.append(waiter)
            lock.unlock()
            DispatchQueue.global().asyncAfter(deadline: deadline) { [self] in
                lock.lock()
                waiters.removeAll { $0 === waiter }
                lock.unlock()
                waiter.resume(false)
            }
        }
    }
}

func testingExpectation(description: String, count: Int = 1) -> TestingExpectation {
    TestingExpectation(description: description, count: count)
}

/// Waits for every expectation, sharing one timeout like `wait(for:timeout:)`.
func testingWait(for expectations: [TestingExpectation], timeout seconds: Double) async {
    let deadline = DispatchTime.now() + seconds
    for exp in expectations {
        let ok = await exp.wait(until: deadline)
        exp.finishWaiting()
        #expect(ok, "timed out waiting for \(exp.description)")
    }
}
