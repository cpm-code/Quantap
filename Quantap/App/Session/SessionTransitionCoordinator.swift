import Foundation

enum TransitionLane: String, CaseIterable, Sendable {
    case armTap
    case outputPipeline
    case remoteTransport
    case dacReopen
}

@MainActor
final class SessionTransitionCoordinator {
    private let teardownBag = DeinitTeardownBag()
    private var tokens: [TransitionLane: UInt64] = [:]

    deinit {
        teardownBag.tearDown()
    }

    func currentToken(for lane: TransitionLane) -> UInt64 {
        tokens[lane] ?? 0
    }

    func task(for lane: TransitionLane) -> Task<Void, Never>? {
        teardownBag.task(forKey: lane.rawValue)
    }

    func isCurrent(lane: TransitionLane, token: UInt64) -> Bool {
        !Task.isCancelled && tokens[lane] == token
    }

    @discardableResult
    func run(
        on lane: TransitionLane,
        session: StreamSession,
        priority: TaskPriority? = nil,
        operation: @escaping @MainActor (SessionAsyncEpoch, UInt64) async -> Void
    ) -> Task<Void, Never> {
        let nextToken = (tokens[lane] ?? 0) &+ 1
        tokens[lane] = nextToken
        let epoch = session.captureAsyncEpoch()
        let task = Task(priority: priority) { @MainActor [weak self] in
            await operation(epoch, nextToken)
            guard let self, tokens[lane] == nextToken else { return }
            teardownBag.storeTask(nil, forKey: lane.rawValue)
        }
        teardownBag.replaceTask(task, forKey: lane.rawValue)
        return task
    }

    func cancel(lane: TransitionLane) {
        tokens[lane] = (tokens[lane] ?? 0) &+ 1
        teardownBag.cancelTask(forKey: lane.rawValue)
    }

    func cancelAll() {
        for lane in TransitionLane.allCases {
            tokens[lane] = (tokens[lane] ?? 0) &+ 1
        }
        teardownBag.cancelAllTasks()
    }

    nonisolated func tearDown() {
        teardownBag.tearDown()
    }
}
