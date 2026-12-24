@testable import Quantap
import SwiftUI
import Testing

extension DashboardStabilityTests {
    struct StatusBadgeCase: Sendable, CustomTestStringConvertible {
        var status: String
        var label: String?
        var failure: Bool

        var testDescription: String {
            status.isEmpty ? "<empty>" : status
        }
    }

    private nonisolated static let hiddenStatusCases: [StatusBadgeCase] = [
        StatusBadgeCase(status: "", label: nil, failure: false),
        StatusBadgeCase(status: "   ", label: nil, failure: false),
        StatusBadgeCase(status: "Idle — start Music and pick a renderer", label: nil, failure: false),
        StatusBadgeCase(status: "Monitoring Music — Start streams to Local DAC", label: nil, failure: false),
        StatusBadgeCase(status: "Streaming — Music → BlackHole → Local DAC Speakers", label: nil, failure: false),
        StatusBadgeCase(status: "Streaming 24-bit/44.1 kHz → MacBook Pro Speakers", label: nil, failure: false),
        StatusBadgeCase(status: "Local DAC exclusive. Streaming 24-bit 44.1 kHz.", label: nil, failure: false),
        StatusBadgeCase(status: "Local DAC connected · exclusive. Start opens ingest.", label: nil, failure: false),
        StatusBadgeCase(status: "Starting MediaServer and outputs…", label: nil, failure: false),
        StatusBadgeCase(status: "Preview streaming — no HAL", label: nil, failure: false),
        StatusBadgeCase(status: "Preview idle — no HAL", label: nil, failure: false),
        StatusBadgeCase(status: "Library — Symphony No.6 (1st movement)", label: nil, failure: false),
        StatusBadgeCase(status: "Open Library (⌘L)", label: nil, failure: false),
    ]

    private nonisolated static let waitStatusCases: [StatusBadgeCase] = [
        StatusBadgeCase(status: "Waiting for Media Renderer or DAC…", label: "Waiting for Media Renderer or DAC…", failure: false),
        StatusBadgeCase(status: "Waiting for an output sink", label: "Waiting for an output sink", failure: false),
        StatusBadgeCase(status: TapLifecycleStartChrome.waitSheet, label: TapLifecycleStartChrome.waitSheet, failure: false),
        StatusBadgeCase(status: TapLifecycleStartChrome.tapMissingPreMint, label: TapLifecycleStartChrome.tapMissingPreMint, failure: false),
        StatusBadgeCase(status: TapLifecycleStartChrome.tapMissingPostMint, label: TapLifecycleStartChrome.tapMissingPostMint, failure: false),
        StatusBadgeCase(status: TapLifecycleStartChrome.preMintNativeLog, label: TapLifecycleStartChrome.preMintNativeLog, failure: false),
        StatusBadgeCase(status: TapLifecycleStartChrome.postMintArmIO, label: TapLifecycleStartChrome.postMintArmIO, failure: false),
        StatusBadgeCase(status: "  Waiting for an output sink  ", label: "Waiting for an output sink", failure: false),
        StatusBadgeCase(status: "Something else", label: "Something else", failure: false),
    ]

    private nonisolated static let failureStatusCases: [StatusBadgeCase] = [
        StatusBadgeCase(status: "Start failed: no device", label: "Start failed: no device", failure: true),
        StatusBadgeCase(status: "Local DAC failed on FiiO KA3 — check Local DAC", label: "Local DAC failed on FiiO KA3 — check Local DAC", failure: true),
        StatusBadgeCase(status: "Renderer error", label: "Renderer error", failure: true),
        StatusBadgeCase(status: "ERROR opening renderer", label: "ERROR opening renderer", failure: true),
        StatusBadgeCase(status: "Failed start", label: "Failed start", failure: true),
    ]

    @Test(arguments: hiddenStatusCases)
    func statusBadgeHidesRoutineLines(_ c: StatusBadgeCase) {
        #expect(DashboardStatusBadge.label(c.status) == c.label, "\(c.status)")
        #expect(DashboardStatusBadge.isFailure(c.status) == c.failure, "\(c.status)")
        #expect(DashboardStatusLine.tone(c.status) == .routine, "\(c.status)")
    }

    @Test(arguments: waitStatusCases)
    func statusBadgeShowsWaitsAndOtherLines(_ c: StatusBadgeCase) {
        #expect(DashboardStatusBadge.label(c.status) == c.label, "\(c.status)")
        #expect(DashboardStatusBadge.isFailure(c.status) == c.failure, "\(c.status)")
        #expect(DashboardStatusLine.tone(c.status) == .attention, "\(c.status)")
    }

    @Test(arguments: failureStatusCases)
    func statusBadgeShowsFailures(_ c: StatusBadgeCase) {
        #expect(DashboardStatusBadge.label(c.status) == c.label, "\(c.status)")
        #expect(DashboardStatusBadge.isFailure(c.status) == c.failure, "\(c.status)")
        #expect(DashboardStatusLine.tone(c.status) == .failure, "\(c.status)")
    }

    @Test(arguments: ["", "   ", "  Streaming  ", "Idle", "Renderer error"])
    func statusLineTrimsAndDropsBlank(_ status: String) {
        let trimmed = status.trimmingCharacters(in: .whitespacesAndNewlines)
        #expect(DashboardStatusLine.text(status) == (trimmed.isEmpty ? nil : trimmed))
        if trimmed.isEmpty {
            #expect(DashboardStatusLine.tone(status) == .routine)
        } else if DashboardStatusBadge.isFailure(trimmed) {
            #expect(DashboardStatusLine.tone(status) == .failure)
        } else if DashboardStatusBadge.label(trimmed) == nil {
            #expect(DashboardStatusLine.tone(status) == .routine)
        } else {
            #expect(DashboardStatusLine.tone(status) == .attention)
        }
    }

    @Test func tapLifecycleStartChromeMintGateEveryBranch() {
        #expect(TapLifecycleStartChrome.BlockReason.allCases == [.waitSheet, .tapMissing, .ioUnarmed])
        for minted in [false, true] {
            #expect(TapLifecycleStartChrome.blockedStatus(reason: .waitSheet, tccMinted: minted) == TapLifecycleStartChrome.waitSheet, "minted=\(minted)")
        }
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: false) == TapLifecycleStartChrome.tapMissingPreMint)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: true) == TapLifecycleStartChrome.tapMissingPostMint)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: false) == TapLifecycleStartChrome.preMintNativeLog)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: true) == TapLifecycleStartChrome.postMintArmIO)
        #expect(TapLifecycleStartChrome.preMintNativeLog.contains("System Audio Recording permission"))
        #expect(TapLifecycleStartChrome.preMintNativeLog.hasPrefix("Press Start "))
        #expect(!(TapLifecycleStartChrome.preMintNativeLog.contains("Play Music")))
        #expect(!(TapLifecycleStartChrome.postMintArmIO.contains("System Audio")))
        #expect(TapLifecycleStartChrome.postMintArmIO.contains("begin audio capture"))
        #expect(TapLifecycleStartChrome.postMintArmIO.hasPrefix("Press Start "))
        #expect(!(TapLifecycleStartChrome.postMintArmIO.contains("Play Music")))

        for line in [
            TapLifecycleStartChrome.preMintNativeLog,
            TapLifecycleStartChrome.postMintArmIO,
            TapLifecycleStartChrome.waitSheet,
            TapLifecycleStartChrome.tapMissingPreMint,
            TapLifecycleStartChrome.tapMissingPostMint,
            "  \(TapLifecycleStartChrome.preMintNativeLog)  ",
        ] {
            #expect(TapLifecycleStartChrome.isStartBlockedWait(line), "\(line)")
        }
        for line in [
            "",
            "Monitoring Music — Start streams to Local DAC",
            "Streaming — Music → Local DAC",
            "Idle — start Music and pick a renderer",
        ] {
            #expect(!(TapLifecycleStartChrome.isStartBlockedWait(line)), "\(line)")
        }

        // Pre-mint wait stays put until mint/arm.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, minted: false, renderer: "Local DAC") == nil)
        // Minted but still unarmed → drop the mint wording.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, renderer: "Local DAC") == TapLifecycleStartChrome.postMintArmIO)
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.postMintArmIO, renderer: "Local DAC") == nil)
        // Armed after mint → monitoring (ingest still needs Start).
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, renderer: "Local DAC") == "Monitoring Music — Start streams to Local DAC")
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.waitSheet, armed: true, canStart: false, renderer: "Local DAC") == "Waiting for an output sink")
        // Already monitoring-shaped after arm — no rewrite loop.
        #expect(TapLifecycleStartChrome.mintStatus("Monitoring Music — Start streams to Local DAC", armed: true, renderer: "Local DAC") == nil)
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, streaming: true, renderer: "Local DAC") == nil)
        // Sheet / missing-tap waits clear the same way once armed.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, minted: false, armed: true, renderer: "KA3") == "Monitoring Music — Start streams to KA3")
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, renderer: "KA3") == TapLifecycleStartChrome.postMintArmIO)
    }

    @Test func waitingForOutputClearsWhenCanStartBecomesTrue() {
        for waitStatus in ["Waiting for Media Renderer or DAC…", "Waiting for an output sink"] {
            #expect(TapLifecycleStartChrome.mintStatus(waitStatus, canStart: false, renderer: "Local DAC") == nil)
            let cleared = TapLifecycleStartChrome.mintStatus(waitStatus, canStart: true, renderer: "Local DAC")
            #expect(cleared == "Monitoring Music — Start streams to Local DAC")
            #expect(DashboardStatusBadge.label(cleared ?? "") == nil)
        }
    }

    struct SinkNameCase: Sendable, CustomTestStringConvertible {
        var usesLocalDAC: Bool
        var usesRemoteHTTP: Bool
        var usesLocalRenderer: Bool
        var rendererName: String
        var monitorOutputName: String
        var idle: Bool
        var want: String

        var testDescription: String {
            "dac=\(usesLocalDAC) remote=\(usesRemoteHTTP) local=\(usesLocalRenderer) idle=\(idle)"
        }
    }

    private nonisolated static let sinkNameCases: [SinkNameCase] = [
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: false,
            rendererName: "Living Room", monitorOutputName: "Mojo 2", idle: false, want: "Mojo 2"
        ),
        SinkNameCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "Living Room", monitorOutputName: "Mojo 2", idle: false, want: "Living Room"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "Living Room", monitorOutputName: "Mojo 2", idle: false,
            want: "Living Room and Mojo 2"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: true,
            rendererName: "Local renderer", monitorOutputName: "Mojo 2", idle: false, want: "Mojo 2"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "Living Room", monitorOutputName: "Mojo 2", idle: true, want: "Mojo 2"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "  ", monitorOutputName: "Mojo 2", idle: false, want: "Mojo 2"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "Living Room", monitorOutputName: "—", idle: false, want: "Living Room"
        ),
        SinkNameCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            rendererName: "—", monitorOutputName: "Mojo 2", idle: false, want: "output"
        ),
        SinkNameCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: false,
            rendererName: "", monitorOutputName: "  ", idle: false, want: "output"
        ),
        SinkNameCase(
            usesLocalDAC: false, usesRemoteHTTP: false, usesLocalRenderer: false,
            rendererName: "", monitorOutputName: "", idle: false, want: "output"
        ),
    ]

    @Test(arguments: sinkNameCases)
    func outputSinkChromeNamesEveryArmedSink(_ c: SinkNameCase) {
        let armed = OutputSinkChrome.Armed(
            usesLocalDAC: c.usesLocalDAC,
            usesRemoteHTTP: c.usesRemoteHTTP,
            usesLocalRenderer: c.usesLocalRenderer,
            rendererName: c.rendererName,
            monitorOutputName: c.monitorOutputName
        )
        #expect(OutputSinkChrome.sinkName(armed, httpSinkIdle: c.idle) == c.want)
        #expect(
            OutputSinkChrome.monitoringLine(sinkName: c.want)
                == "Monitoring Music — Start streams to \(c.want)"
        )
        #expect(OutputSinkChrome.openingLine(sinkName: c.want) == "Opening \(c.want)…")
        #expect(
            OutputSinkChrome.waitingLine(sinkName: c.want, musicSource: true, captureSourceName: "Music")
                == "Waiting for Music — \(c.want) armed"
        )
        #expect(
            OutputSinkChrome.waitingLine(sinkName: c.want, musicSource: false, captureSourceName: "Loopback")
                == "Waiting for Loopback — \(c.want) armed"
        )
    }

    struct ListenGateCase: Sendable, CustomTestStringConvertible {
        var usesLocalDAC: Bool
        var usesRemoteHTTP: Bool
        var usesLocalRenderer: Bool
        var streaming: Bool
        var monitorLive: Bool
        var dacLive: Bool
        var remotePlaying: Bool
        var idle: Bool
        var clients: Int
        var sawGet: Bool
        var wantBind: Bool
        var wantRemoteReady: Bool
        var wantSinksReady: Bool

        var testDescription: String {
            "dac=\(usesLocalDAC) remote=\(usesRemoteHTTP) local=\(usesLocalRenderer) stream=\(streaming)"
        }
    }

    private nonisolated static func listenCase(
        dac: Bool = false,
        remote: Bool = false,
        local: Bool = false,
        streaming: Bool = true,
        monitorLive: Bool = true,
        dacLive: Bool = true,
        playing: Bool = false,
        idle: Bool = false,
        clients: Int = 0,
        sawGet: Bool = false,
        bind: Bool,
        remoteReady: Bool,
        sinksReady: Bool
    ) -> ListenGateCase {
        ListenGateCase(
            usesLocalDAC: dac, usesRemoteHTTP: remote, usesLocalRenderer: local,
            streaming: streaming, monitorLive: monitorLive, dacLive: dacLive,
            remotePlaying: playing, idle: idle, clients: clients, sawGet: sawGet,
            wantBind: bind, wantRemoteReady: remoteReady, wantSinksReady: sinksReady
        )
    }

    private nonisolated static let listenGateCases: [ListenGateCase] = [
        listenCase(remote: true, streaming: false, monitorLive: false, dacLive: false, bind: false, remoteReady: false, sinksReady: false),
        listenCase(dac: true, monitorLive: false, dacLive: false, bind: true, remoteReady: true, sinksReady: false),
        listenCase(dac: true, bind: false, remoteReady: true, sinksReady: true),
        listenCase(dac: true, remote: true, bind: true, remoteReady: false, sinksReady: false),
        listenCase(dac: true, remote: true, playing: true, clients: 1, bind: false, remoteReady: true, sinksReady: true),
        listenCase(dac: true, remote: true, playing: true, sawGet: true, bind: true, remoteReady: false, sinksReady: false),
        listenCase(dac: true, remote: true, playing: true, bind: false, remoteReady: false, sinksReady: false),
        listenCase(dac: true, remote: true, idle: true, bind: false, remoteReady: false, sinksReady: true),
        listenCase(remote: true, monitorLive: false, dacLive: false, idle: true, bind: false, remoteReady: false, sinksReady: false),
        listenCase(remote: true, monitorLive: false, dacLive: false, bind: true, remoteReady: false, sinksReady: false),
        listenCase(remote: true, dacLive: false, bind: true, remoteReady: false, sinksReady: false),
        listenCase(remote: true, dacLive: false, playing: true, bind: false, remoteReady: false, sinksReady: false),
        listenCase(remote: true, dacLive: false, playing: true, clients: 1, bind: false, remoteReady: true, sinksReady: true),
        listenCase(remote: true, dacLive: false, idle: true, bind: false, remoteReady: false, sinksReady: false),
        listenCase(remote: true, dacLive: false, playing: true, idle: true, clients: 1, bind: false, remoteReady: false, sinksReady: false),
        listenCase(dac: true, local: true, bind: true, remoteReady: false, sinksReady: false),
        listenCase(dac: true, local: true, playing: true, clients: 1, bind: false, remoteReady: true, sinksReady: true),
    ]

    @Test(arguments: listenGateCases)
    func listenGatesCoverBindReadyAndIdleHTTP(_ c: ListenGateCase) {
        let listen = OutputSinkChrome.Listen(
            armed: OutputSinkChrome.Armed(
                usesLocalDAC: c.usesLocalDAC,
                usesRemoteHTTP: c.usesRemoteHTTP,
                usesLocalRenderer: c.usesLocalRenderer,
                rendererName: "Living Room",
                monitorOutputName: "Mojo 2"
            ),
            isStreaming: c.streaming,
            monitorLive: c.monitorLive,
            dacLive: c.dacLive,
            remotePlaying: c.remotePlaying,
            httpSinkIdle: c.idle,
            httpClients: c.clients,
            remoteHTTPSawGet: c.sawGet
        )
        #expect(OutputSinkChrome.playBindNeeded(listen) == c.wantBind)
        #expect(OutputSinkChrome.remoteSinkReady(listen) == c.wantRemoteReady)
        #expect(OutputSinkChrome.sinksReady(listen) == c.wantSinksReady)
        #expect(
            OutputSinkChrome.localDACArmWritesTransportStatus(listen)
                == (!c.usesRemoteHTTP && !c.usesLocalRenderer)
        )
    }

    struct PanicMuteCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var dacMuted: Bool
        var showsRemote: Bool
        var remoteMuted: Bool
        var engaged: Bool

        var testDescription: String {
            "dac=\(showsDAC)/\(dacMuted) remote=\(showsRemote)/\(remoteMuted)"
        }
    }

    @Test(arguments: [
        PanicMuteCase(showsDAC: true, dacMuted: true, showsRemote: false, remoteMuted: false, engaged: true),
        PanicMuteCase(showsDAC: true, dacMuted: true, showsRemote: true, remoteMuted: false, engaged: false),
        PanicMuteCase(showsDAC: true, dacMuted: true, showsRemote: true, remoteMuted: true, engaged: true),
        PanicMuteCase(showsDAC: false, dacMuted: false, showsRemote: true, remoteMuted: true, engaged: true),
        PanicMuteCase(showsDAC: false, dacMuted: false, showsRemote: false, remoteMuted: true, engaged: false),
        PanicMuteCase(showsDAC: true, dacMuted: false, showsRemote: false, remoteMuted: false, engaged: false),
    ])
    func panicMuteEngagesOnlyWhenEveryShownSinkIsMuted(_ c: PanicMuteCase) {
        #expect(
            OutputSinkChrome.panicMuteEngaged(
                showsDAC: c.showsDAC,
                dacMuted: c.dacMuted,
                showsRemoteVolume: c.showsRemote,
                remoteMuted: c.remoteMuted
            ) == c.engaged
        )
    }

    struct HTTPSinkBindPlayCase: Sendable {
        let usesLocalDAC: Bool
        let usesRemoteHTTP: Bool
        let usesLocalRenderer: Bool
        let streaming: Bool
        let remotePlaying: Bool
        let idle: Bool
        let clients: Int
        let sawGet: Bool
        let wantPlay: Bool
    }

    @Test(arguments: [
        HTTPSinkBindPlayCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: true, remotePlaying: true, idle: false, clients: 0, sawGet: false, wantPlay: false
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: true, remotePlaying: true, idle: false, clients: 0, sawGet: true, wantPlay: true
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: true, remotePlaying: false, idle: false, clients: 0, sawGet: false, wantPlay: true
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: true, remotePlaying: false, idle: true, clients: 0, sawGet: false, wantPlay: false
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: true,
            streaming: true, remotePlaying: true, idle: false, clients: 0, sawGet: false, wantPlay: false
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: true,
            streaming: true, remotePlaying: false, idle: false, clients: 0, sawGet: false, wantPlay: true
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: true, remotePlaying: true, idle: false, clients: 1, sawGet: true, wantPlay: false
        ),
        HTTPSinkBindPlayCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            streaming: false, remotePlaying: false, idle: false, clients: 0, sawGet: false, wantPlay: false
        ),
    ])
    func httpSinkBindPlaysOnlyWhenTheSinkNeedsPlay(_ c: HTTPSinkBindPlayCase) {
        let listen = OutputSinkChrome.Listen(
            armed: OutputSinkChrome.Armed(
                usesLocalDAC: c.usesLocalDAC,
                usesRemoteHTTP: c.usesRemoteHTTP,
                usesLocalRenderer: c.usesLocalRenderer,
                rendererName: "Living Room",
                monitorOutputName: "Mojo 2"
            ),
            isStreaming: c.streaming,
            monitorLive: true,
            dacLive: c.usesLocalDAC,
            remotePlaying: c.remotePlaying,
            httpSinkIdle: c.idle,
            httpClients: c.clients,
            remoteHTTPSawGet: c.sawGet
        )
        #expect(OutputSinkChrome.httpSinkBindShouldPlay(listen) == c.wantPlay)
    }

    struct SinkReadyStatusCase: Sendable {
        let usesLocalDAC: Bool
        let usesRemoteHTTP: Bool
        let usesLocalRenderer: Bool
        let dacLive: Bool
        let remotePlaying: Bool
        let clients: Int
        let current: String
        let want: OutputSinkChrome.StatusMove
    }

    @Test(arguments: [
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: false,
            dacLive: false, remotePlaying: false, clients: 0,
            current: "Streaming 24-bit 44.1 kHz → Mojo 2", want: .waiting
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: false,
            dacLive: true, remotePlaying: false, clients: 0,
            current: "Waiting for Music — Mojo 2 armed", want: .live
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: true,
            dacLive: true, remotePlaying: false, clients: 0,
            current: "Streaming 24-bit 44.1 kHz → Mojo 2", want: .waiting
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: true,
            dacLive: true, remotePlaying: true, clients: 1,
            current: "Waiting for Music — Mojo 2 armed", want: .live
        ),
        SinkReadyStatusCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            dacLive: false, remotePlaying: true, clients: 0,
            current: "Streaming 24-bit 44.1 kHz → Living Room", want: .waiting
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            dacLive: true, remotePlaying: true, clients: 1,
            current: "Opening Living Room and Mojo 2…", want: .live
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: true, usesLocalRenderer: false,
            dacLive: false, remotePlaying: true, clients: 1,
            current: "Streaming 24-bit 44.1 kHz → Living Room and Mojo 2", want: .waiting
        ),
        SinkReadyStatusCase(
            usesLocalDAC: true, usesRemoteHTTP: false, usesLocalRenderer: false,
            dacLive: true, remotePlaying: false, clients: 0,
            current: "Streaming 24-bit 44.1 kHz → Old DAC", want: .live
        ),
        SinkReadyStatusCase(
            usesLocalDAC: false, usesRemoteHTTP: true, usesLocalRenderer: false,
            dacLive: false, remotePlaying: true, clients: 1,
            current: "Streaming 24-bit 44.1 kHz → Kitchen", want: .live
        ),
        SinkReadyStatusCase(
            usesLocalDAC: false, usesRemoteHTTP: false, usesLocalRenderer: false,
            dacLive: false, remotePlaying: false, clients: 0,
            current: "Streaming 24-bit 44.1 kHz → output", want: .waiting
        ),
    ])
    func sinkReadyMovesTheStatusLineForEveryArmedMode(_ c: SinkReadyStatusCase) {
        let listen = OutputSinkChrome.Listen(
            armed: OutputSinkChrome.Armed(
                usesLocalDAC: c.usesLocalDAC,
                usesRemoteHTTP: c.usesRemoteHTTP,
                usesLocalRenderer: c.usesLocalRenderer,
                rendererName: "Living Room",
                monitorOutputName: "Mojo 2"
            ),
            isStreaming: true,
            monitorLive: true,
            dacLive: c.dacLive,
            remotePlaying: c.remotePlaying,
            httpSinkIdle: false,
            httpClients: c.clients,
            remoteHTTPSawGet: c.clients > 0
        )
        #expect(OutputSinkChrome.statusMove(current: c.current, listen: listen) == c.want)
    }

    struct SinkFailedLineCase: Sendable {
        let usesRemoteHTTP: Bool
        let usesLocalRenderer: Bool
        let message: String
        let want: String
    }

    @Test(arguments: [
        SinkFailedLineCase(
            usesRemoteHTTP: true, usesLocalRenderer: false, message: "timeout", want: "Remote renderer failed: timeout"
        ),
        SinkFailedLineCase(usesRemoteHTTP: true, usesLocalRenderer: false, message: "  ", want: "Remote renderer failed"),
        SinkFailedLineCase(
            usesRemoteHTTP: false, usesLocalRenderer: true, message: "HAL did not start",
            want: "Renderer failed: HAL did not start"
        ),
        SinkFailedLineCase(usesRemoteHTTP: false, usesLocalRenderer: true, message: "", want: "Renderer failed"),
        SinkFailedLineCase(
            usesRemoteHTTP: false, usesLocalRenderer: false, message: "HTTP stream never bound a port",
            want: "Output failed: HTTP stream never bound a port"
        ),
        SinkFailedLineCase(usesRemoteHTTP: false, usesLocalRenderer: false, message: "", want: "Output failed"),
    ])
    func sinkFailedLineCoversRemoteLocalRendererAndLocalDAC(_ c: SinkFailedLineCase) {
        let line = OutputSinkChrome.sinkFailedLine(
            usesRemoteHTTP: c.usesRemoteHTTP, usesLocalRenderer: c.usesLocalRenderer, message: c.message
        )
        #expect(line == c.want)
        #expect(DashboardStatusBadge.isFailure(line))
        #expect(OutputSinkChrome.isFailedSinkStatus(line, localDACFailedPrefix: "Local DAC failed on "))
        #expect(!OutputSinkChrome.isFailedSinkStatus(
            "Waiting for Music — Living Room armed", localDACFailedPrefix: "Local DAC failed on "
        ))
    }

    @Test func macSpeakerCaptionIsBitPerfectOnlyWhenInteger() {
        let speakers = HALHardwareVolumeKind.builtin
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: speakers,
            client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
            integerDeclined: false
        ) == "Integer mode · Mac speakers")
        for client in [DACHALClientKind.float32, .idle] {
            let line = OutputVolumePathCaption.line(usesHardwareVolume: true, kind: speakers, client: client, integerDeclined: false)
            #expect(line == "Float mode · Mac speakers")
            #expect(!(line.contains("bit-perfect")), "\(client)")
        }
        let declined = OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: speakers,
            client: .float32Declined,
            integerDeclined: true
        )
        #expect(declined == "Float mode (integer unsupported) · Mac speakers")
        #expect(!(declined.contains("bit-perfect")))
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: false,
            kind: speakers,
            client: .float32,
            integerDeclined: false
        ) == "Software volume · Mac speakers held at 100%")
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: .usbDAC,
            client: .float32,
            integerDeclined: false
        ) == "PCM bit-perfect · USB DAC chip")
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: .device,
            client: .float32,
            integerDeclined: false
        ) == "Float mode · device volume")
    }

    @Test func dACClientBadgeIsGreenForIntegerAndOrangeForFloat() {
        let integer = DACClientBadgeTone.tone(
            client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
            integerDeclined: false
        )
        #expect(integer == .integer)
        #expect(DACClientBadgeTone.tone(client: .float32, integerDeclined: false) == .float)
        #expect(DACClientBadgeTone.tone(client: .float32Declined, integerDeclined: true) == .float)
        #expect(DACClientBadgeTone.tone(client: .idle, integerDeclined: true) == .float)
        #expect(DACClientBadgeTone.tone(client: .idle, integerDeclined: false) == .idle)
        #expect(integer.color == Color.green)
        #expect(DACClientBadgeTone.float.color == Color.orange)
    }

    @Test func hopWordsAreGreenForIntegerAndOrangeForFloat() {
        let integers: [HopWidth] = [.int16, .int24, .int16in24, .int16in32, .int24in32, .int32]
        for width in integers {
            #expect(width.isIntegerWord, "\(width.label)")
            #expect(!(width.isFloat), "\(width.label)")
            #expect(HopWordChrome.color(width) == Color.green, "\(width.label)")
        }
        for width in [HopWidth.float32, .float64] {
            #expect(width.isFloat, "\(width.label)")
            #expect(!(width.isIntegerWord), "\(width.label)")
            #expect(HopWordChrome.color(width) == Color.orange, "\(width.label)")
        }
        #expect(HopWordChrome.color(.unknown) == Color.primary)
    }
}
