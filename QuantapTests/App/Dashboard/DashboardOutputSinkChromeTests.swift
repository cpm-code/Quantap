@testable import Quantap
import Testing

@MainActor
struct DashboardOutputSinkChromeTests {
    struct SinkCase: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var destination: String
        var hop: String
        var armed: Bool
        var header: String
        var hover: String
        var checklist: String
        var pathExclusive: String?
        var pathShared: String?
        var httpOut: String

        var testDescription: String {
            label
        }
    }

    struct VolumeCase: Sendable, CustomTestStringConvertible {
        var label: String
        var showsDAC: Bool
        var dacMuted: Bool
        var dacPercent: Double
        var dacMode: String
        var showsRemote: Bool
        var remoteLoaded: Bool
        var remoteMuted: Bool
        var remotePercent: Int
        var expected: String

        var testDescription: String {
            label
        }
    }

    struct DiagnosticsCase: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var integerClient: Bool
        var hardwareVolume: Bool
        var exclusive: Bool
        var expected: String

        var testDescription: String {
            label
        }
    }

    struct NamedCase: Sendable, CustomTestStringConvertible {
        var raw: String
        var named: String?

        var testDescription: String {
            raw.isEmpty ? "<empty>" : raw
        }
    }

    private nonisolated static func facts(
        usesLocalDAC: Bool,
        usesLocalRenderer: Bool = false,
        remoteMode: Bool = false,
        remoteSelected: Bool = false,
        rendererName: String = "",
        monitorName: String = "KA3",
        monitorArmed: Bool = true
    ) -> OutputSinkChrome.Facts {
        OutputSinkChrome.Facts(
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: remoteMode,
            remoteSelected: remoteSelected,
            rendererName: rendererName,
            monitorName: monitorName,
            monitorArmed: monitorArmed
        )
    }

    private nonisolated static let sinkCases: [SinkCase] = [
        SinkCase(
            label: "local DAC armed",
            facts: facts(usesLocalDAC: true),
            destination: "KA3",
            hop: "DAC · KA3",
            armed: true,
            header: "Local DAC KA3",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "KA3",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC last word",
            facts: facts(usesLocalDAC: true, monitorName: "FiiO KA3"),
            destination: "FiiO KA3",
            hop: "DAC · KA3",
            armed: true,
            header: "Local DAC FiiO KA3",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "FiiO KA3",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC speakers",
            facts: facts(usesLocalDAC: true, monitorName: "MacBook Pro Speakers"),
            destination: "MacBook Pro Speakers",
            hop: "DAC · Speakers",
            armed: true,
            header: "Local DAC MacBook Pro Speakers",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "MacBook Pro Speakers",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC unarmed",
            facts: facts(usesLocalDAC: true, monitorArmed: false),
            destination: "KA3",
            hop: "DAC · KA3",
            armed: false,
            header: "Local DAC KA3",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "KA3",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC unnamed",
            facts: facts(usesLocalDAC: true, monitorName: "—"),
            destination: "—",
            hop: "—",
            armed: false,
            header: "Local DAC —",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC blank name",
            facts: facts(usesLocalDAC: true, monitorName: "  "),
            destination: "—",
            hop: "—",
            armed: false,
            header: "Local DAC —",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local DAC padded name",
            facts: facts(usesLocalDAC: true, monitorName: " KA3 "),
            destination: "KA3",
            hop: "DAC · KA3",
            armed: true,
            header: "Local DAC KA3",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "KA3",
            pathExclusive: "DAC exclusive",
            pathShared: "DAC shared",
            httpOut: "—"
        ),
        SinkCase(
            label: "local renderer with monitor",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap"),
            destination: "Local renderer · KA3",
            hop: "DAC · KA3",
            armed: true,
            header: "Local renderer · KA3",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "Local renderer · KA3",
            pathExclusive: "Local renderer · DAC exclusive",
            pathShared: "Local renderer · DAC shared",
            httpOut: "Quantap"
        ),
        SinkCase(
            label: "local renderer unnamed monitor",
            facts: facts(
                usesLocalDAC: true,
                usesLocalRenderer: true,
                rendererName: "Quantap",
                monitorName: "—",
                monitorArmed: false
            ),
            destination: "Quantap",
            hop: "—",
            armed: false,
            header: "Quantap",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "Quantap",
            pathExclusive: "Local renderer · DAC exclusive",
            pathShared: "Local renderer · DAC shared",
            httpOut: "Quantap"
        ),
        SinkCase(
            label: "local renderer unnamed both",
            facts: facts(
                usesLocalDAC: true,
                usesLocalRenderer: true,
                rendererName: "",
                monitorName: "—",
                monitorArmed: false
            ),
            destination: "Local renderer",
            hop: "—",
            armed: false,
            header: "Local renderer",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "Local renderer",
            pathExclusive: "Local renderer · DAC exclusive",
            pathShared: "Local renderer · DAC shared",
            httpOut: "Local renderer"
        ),
        SinkCase(
            label: "renderer only selected",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX",
                monitorArmed: false
            ),
            destination: "LSX",
            hop: "Renderer · LSX",
            armed: true,
            header: "LSX",
            hover: "Waiting for a remote renderer.",
            checklist: "LSX",
            pathExclusive: "LSX",
            pathShared: "LSX",
            httpOut: "LSX"
        ),
        SinkCase(
            label: "renderer only unselected",
            facts: facts(usesLocalDAC: false, remoteMode: true, monitorArmed: false),
            destination: "Remote renderer",
            hop: "—",
            armed: false,
            header: "Remote renderer",
            hover: "Waiting for a remote renderer.",
            checklist: "Remote renderer",
            pathExclusive: "Remote renderer",
            pathShared: "Remote renderer",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer only leftover Local DAC",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Local DAC",
                monitorArmed: false
            ),
            destination: "Remote renderer",
            hop: "—",
            armed: false,
            header: "Remote renderer",
            hover: "Waiting for a remote renderer.",
            checklist: "Remote renderer",
            pathExclusive: "Remote renderer",
            pathShared: "Remote renderer",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer only leftover local renderer",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Quantap",
                monitorArmed: false
            ),
            destination: "Remote renderer",
            hop: "—",
            armed: false,
            header: "Remote renderer",
            hover: "Waiting for a remote renderer.",
            checklist: "Remote renderer",
            pathExclusive: "Remote renderer",
            pathShared: "Remote renderer",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer only unnamed",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "  ",
                monitorName: "—",
                monitorArmed: false
            ),
            destination: "Remote renderer",
            hop: "—",
            armed: false,
            header: "Remote renderer",
            hover: "Waiting for a remote renderer.",
            checklist: "Remote renderer",
            pathExclusive: "Remote renderer",
            pathShared: "Remote renderer",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer only dash name",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "—",
                monitorArmed: false
            ),
            destination: "Remote renderer",
            hop: "—",
            armed: false,
            header: "Remote renderer",
            hover: "Waiting for a remote renderer.",
            checklist: "Remote renderer",
            pathExclusive: "Remote renderer",
            pathShared: "Remote renderer",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer and monitor ready",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX"
            ),
            destination: "LSX · KA3",
            hop: "LSX · DAC · KA3",
            armed: true,
            header: "LSX · KA3",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "LSX · KA3",
            pathExclusive: "LSX · DAC exclusive",
            pathShared: "LSX · DAC shared",
            httpOut: "LSX"
        ),
        SinkCase(
            label: "monitor without renderer",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: false, rendererName: ""),
            destination: "Remote renderer · KA3",
            hop: "Remote renderer · DAC · KA3",
            armed: false,
            header: "Remote renderer · KA3",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "Remote renderer · KA3",
            pathExclusive: "Remote renderer · DAC exclusive",
            pathShared: "Remote renderer · DAC shared",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "monitor leftover Local DAC",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Local DAC"
            ),
            destination: "Remote renderer · KA3",
            hop: "Remote renderer · DAC · KA3",
            armed: false,
            header: "Remote renderer · KA3",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "Remote renderer · KA3",
            pathExclusive: "Remote renderer · DAC exclusive",
            pathShared: "Remote renderer · DAC shared",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "monitor unnamed renderer selected",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: true,
                rendererName: " "
            ),
            destination: "Remote renderer · KA3",
            hop: "Remote renderer · DAC · KA3",
            armed: false,
            header: "Remote renderer · KA3",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "Remote renderer · KA3",
            pathExclusive: "Remote renderer · DAC exclusive",
            pathShared: "Remote renderer · DAC shared",
            httpOut: "None selected"
        ),
        SinkCase(
            label: "renderer ready DAC unarmed",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX",
                monitorArmed: false
            ),
            destination: "LSX · KA3",
            hop: "LSX · DAC · KA3",
            armed: false,
            header: "LSX · KA3",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "LSX · KA3",
            pathExclusive: "LSX · DAC exclusive",
            pathShared: "LSX · DAC shared",
            httpOut: "LSX"
        ),
        SinkCase(
            label: "renderer ready DAC unnamed",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX",
                monitorName: "—"
            ),
            destination: "LSX",
            hop: "Renderer · LSX",
            armed: false,
            header: "LSX",
            hover: "Waiting for a remote renderer and Local DAC monitor.",
            checklist: "LSX",
            pathExclusive: "LSX · DAC exclusive",
            pathShared: "LSX · DAC shared",
            httpOut: "LSX"
        ),
        SinkCase(
            label: "neither remote nor DAC",
            facts: facts(usesLocalDAC: false, monitorName: "—", monitorArmed: false),
            destination: "—",
            hop: "—",
            armed: false,
            header: "—",
            hover: "Waiting for a Local DAC or renderer.",
            checklist: "",
            pathExclusive: nil,
            pathShared: nil,
            httpOut: "—"
        ),
    ]

    private nonisolated static let volumeCases: [VolumeCase] = [
        VolumeCase(label: "DAC unmuted", showsDAC: true, dacMuted: false, dacPercent: 40, dacMode: "Software", showsRemote: false, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "40% · Software"),
        VolumeCase(label: "DAC muted", showsDAC: true, dacMuted: true, dacPercent: 40, dacMode: "USB", showsRemote: false, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "Muted · USB"),
        VolumeCase(label: "DAC zero", showsDAC: true, dacMuted: false, dacPercent: 0, dacMode: "Software", showsRemote: false, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "0% · Software"),
        VolumeCase(label: "DAC full", showsDAC: true, dacMuted: false, dacPercent: 100, dacMode: "USB", showsRemote: false, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "100% · USB"),
        VolumeCase(label: "remote loaded", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: true, remoteMuted: false, remotePercent: 33, expected: "33%"),
        VolumeCase(label: "remote muted", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: true, remoteMuted: true, remotePercent: 33, expected: "Mute"),
        VolumeCase(label: "remote unloaded", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "—"),
        VolumeCase(label: "remote unloaded muted", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: false, remoteMuted: true, remotePercent: 40, expected: "—"),
        VolumeCase(label: "remote clamp high", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: true, remoteMuted: false, remotePercent: 140, expected: "100%"),
        VolumeCase(label: "remote clamp low", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: true, remoteMuted: false, remotePercent: -4, expected: "0%"),
        VolumeCase(label: "both loaded", showsDAC: true, dacMuted: false, dacPercent: 40, dacMode: "Software", showsRemote: true, remoteLoaded: true, remoteMuted: false, remotePercent: 33, expected: "40% · Software · 33%"),
        VolumeCase(label: "both DAC muted remote mute", showsDAC: true, dacMuted: true, dacPercent: 40, dacMode: "USB", showsRemote: true, remoteLoaded: true, remoteMuted: true, remotePercent: 33, expected: "Muted · USB · Mute"),
        VolumeCase(label: "both remote unloaded", showsDAC: true, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: true, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "80% · Software · —"),
        VolumeCase(label: "neither", showsDAC: false, dacMuted: false, dacPercent: 80, dacMode: "Software", showsRemote: false, remoteLoaded: false, remoteMuted: false, remotePercent: 100, expected: "—"),
    ]

    private nonisolated static let diagnosticsCases: [DiagnosticsCase] = [
        DiagnosticsCase(label: "local integer USB shared", facts: facts(usesLocalDAC: true), integerClient: true, hardwareVolume: true, exclusive: false, expected: "Output: KA3 · Integer mode · USB hardware volume · Shared"),
        DiagnosticsCase(label: "local integer USB exclusive", facts: facts(usesLocalDAC: true), integerClient: true, hardwareVolume: true, exclusive: true, expected: "Output: KA3 · Integer mode · USB hardware volume · Exclusive"),
        DiagnosticsCase(label: "local integer software shared", facts: facts(usesLocalDAC: true), integerClient: true, hardwareVolume: false, exclusive: false, expected: "Output: KA3 · Integer mode · Software volume · Shared"),
        DiagnosticsCase(label: "local integer software exclusive", facts: facts(usesLocalDAC: true), integerClient: true, hardwareVolume: false, exclusive: true, expected: "Output: KA3 · Integer mode · Software volume · Exclusive"),
        DiagnosticsCase(label: "local float USB shared", facts: facts(usesLocalDAC: true), integerClient: false, hardwareVolume: true, exclusive: false, expected: "Output: KA3 · Float32 mode · USB hardware volume · Shared"),
        DiagnosticsCase(label: "local float USB exclusive", facts: facts(usesLocalDAC: true), integerClient: false, hardwareVolume: true, exclusive: true, expected: "Output: KA3 · Float32 mode · USB hardware volume · Exclusive"),
        DiagnosticsCase(label: "local float software shared", facts: facts(usesLocalDAC: true), integerClient: false, hardwareVolume: false, exclusive: false, expected: "Output: KA3 · Float32 mode · Software volume · Shared"),
        DiagnosticsCase(label: "local float software exclusive", facts: facts(usesLocalDAC: true), integerClient: false, hardwareVolume: false, exclusive: true, expected: "Output: KA3 · Float32 mode · Software volume · Exclusive"),
        DiagnosticsCase(label: "local unnamed DAC", facts: facts(usesLocalDAC: true, monitorName: "—"), integerClient: true, hardwareVolume: true, exclusive: false, expected: "Output: — · Integer mode · USB hardware volume · Shared"),
        DiagnosticsCase(
            label: "monitor named renderer",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX"),
            integerClient: false,
            hardwareVolume: false,
            exclusive: true,
            expected: "Output: LSX · KA3 · Float32 mode · Software volume · Exclusive"
        ),
        DiagnosticsCase(
            label: "monitor unnamed renderer",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: false, rendererName: ""),
            integerClient: false,
            hardwareVolume: false,
            exclusive: true,
            expected: "Output: Remote renderer · KA3 · Float32 mode · Software volume · Exclusive"
        ),
        DiagnosticsCase(
            label: "monitor leftover Local DAC",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: false, rendererName: "Local DAC"),
            integerClient: false,
            hardwareVolume: false,
            exclusive: true,
            expected: "Output: Remote renderer · KA3 · Float32 mode · Software volume · Exclusive"
        ),
        DiagnosticsCase(
            label: "renderer only named",
            facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "LSX", monitorArmed: false),
            integerClient: false,
            hardwareVolume: false,
            exclusive: false,
            expected: "Output: Remote renderer · Renderer: LSX"
        ),
        DiagnosticsCase(
            label: "renderer only unnamed",
            facts: facts(usesLocalDAC: false, remoteMode: true, rendererName: "  ", monitorName: "—", monitorArmed: false),
            integerClient: true,
            hardwareVolume: true,
            exclusive: true,
            expected: "Output: Remote renderer · Renderer: None"
        ),
        DiagnosticsCase(
            label: "renderer only leftover Local DAC",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Local DAC",
                monitorName: "—",
                monitorArmed: false
            ),
            integerClient: true,
            hardwareVolume: true,
            exclusive: true,
            expected: "Output: Remote renderer · Renderer: None"
        ),
    ]
    private nonisolated static let namedCases: [NamedCase] = [
        NamedCase(raw: "", named: nil),
        NamedCase(raw: "  ", named: nil),
        NamedCase(raw: "—", named: nil),
        NamedCase(raw: " — ", named: nil),
        NamedCase(raw: "KA3", named: "KA3"),
        NamedCase(raw: " KA3 ", named: "KA3"),
        NamedCase(raw: "LSX", named: "LSX"),
    ]

    @Test(arguments: sinkCases)
    func sinkChromeFollowsEachTopology(_ c: SinkCase) {
        #expect(OutputSinkChrome.destinationLabel(c.facts) == c.destination, "\(c.label)")
        #expect(OutputSinkChrome.sinkHopDetail(c.facts) == c.hop, "\(c.label)")
        #expect(OutputSinkChrome.sinkArmed(c.facts) == c.armed, "\(c.label)")
        #expect(OutputSinkChrome.headerSinkCaption(c.facts) == c.header, "\(c.label)")
        #expect(OutputSinkChrome.startBlockedHover(facts: c.facts) == c.hover, "\(c.label)")
        #expect(OutputSinkChrome.checklistOutputName(c.facts) == c.checklist, "\(c.label)")
        #expect(OutputSinkChrome.diagnosticsPathSink(facts: c.facts, dacExclusive: true) == c.pathExclusive, "\(c.label)")
        #expect(OutputSinkChrome.diagnosticsPathSink(facts: c.facts, dacExclusive: false) == c.pathShared, "\(c.label)")
        #expect(
            OutputSinkChrome.headerRouteCaption(
                loopbackName: "BlackHole 2ch",
                alertCaption: "Alerts stay on Speakers",
                facts: c.facts
            ) == "BlackHole 2ch is System Default. Alerts stay on Speakers. \(c.header).",
            "\(c.label)"
        )
        #expect(OutputSinkChrome.volumeHopDetail(usesLocalDAC: c.facts.usesLocalDAC) == (c.facts.usesLocalDAC ? nil : "Renderer"), "\(c.label)")
        #expect(OutputSinkChrome.remoteRendererReady(c.facts) == (c.facts.remoteSelected && OutputSinkChrome.named(c.facts.rendererName) != nil), "\(c.label)")
        #expect(OutputSinkChrome.dacArmed(c.facts) == (c.facts.monitorArmed && OutputSinkChrome.named(c.facts.monitorName) != nil), "\(c.label)")
        #expect(
            OutputSinkChrome.selectedRemoteRendererName(c.facts)
                == (c.facts.remoteMode && c.facts.remoteSelected ? OutputSinkChrome.named(c.facts.rendererName) : nil),
            "\(c.label)"
        )
        #expect(OutputSinkChrome.httpOutRendererRow(c.facts) == c.httpOut, "\(c.label)")
    }

    @Test func startBlockedLineIsStable() {
        #expect(OutputSinkChrome.startBlockedLine == "Waiting for an output sink")
        #expect(OutputSinkChrome.sleepStoppedLine == "Sleep stopped capture — Start to resume")
    }

    @Test(arguments: namedCases)
    func namedTrimsBlankAndDash(_ c: NamedCase) {
        #expect(OutputSinkChrome.named(c.raw) == c.named)
        #expect(OutputSinkChrome.displayName(c.raw) == (c.named ?? "—"))
        #expect(OutputSinkChrome.diagnosticsLoopbackLabel(c.raw) == (c.named ?? "none"))
        #expect(
            OutputSinkChrome.loopbackRouteCaption(loopbackName: c.raw)
                == "Set \(c.named ?? "the loopback") as System Default in System Settings → Sound → Output so Music routes into Quantap."
        )
        #expect(
            OutputSinkChrome.headerRouteCaption(
                loopbackName: c.raw,
                alertCaption: "Alerts stay on Speakers",
                facts: Self.facts(usesLocalDAC: true)
            ) == "\(c.named ?? "Loopback") is System Default. Alerts stay on Speakers. Local DAC KA3."
        )
    }

    struct MonitorCaptionCase: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var volumeUnknown: Bool
        var expected: String?

        var testDescription: String {
            label
        }
    }

    private nonisolated static let monitorCaptionCases: [MonitorCaptionCase] = [
        MonitorCaptionCase(
            label: "local DAC known",
            facts: facts(usesLocalDAC: true),
            volumeUnknown: false,
            expected: nil
        ),
        MonitorCaptionCase(
            label: "local DAC unmeasured",
            facts: facts(usesLocalDAC: true),
            volumeUnknown: true,
            expected: "KA3 is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        ),
        MonitorCaptionCase(
            label: "local DAC unnamed unmeasured",
            facts: facts(usesLocalDAC: true, monitorName: "—"),
            volumeUnknown: true,
            expected: "This output is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        ),
        MonitorCaptionCase(
            label: "local DAC padded unmeasured",
            facts: facts(usesLocalDAC: true, monitorName: " KA3 "),
            volumeUnknown: true,
            expected: "KA3 is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        ),
        MonitorCaptionCase(
            label: "local renderer",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap"),
            volumeUnknown: false,
            expected: "Local renderer takes exclusive control of KA3 when started"
        ),
        MonitorCaptionCase(
            label: "local renderer unnamed",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap", monitorName: "  "),
            volumeUnknown: false,
            expected: "Local renderer takes exclusive control of This output when started"
        ),
        MonitorCaptionCase(
            label: "remote monitor",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX"),
            volumeUnknown: false,
            expected: "KA3 monitors the remote stream."
        ),
        MonitorCaptionCase(
            label: "remote monitor unnamed",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX", monitorName: "—"),
            volumeUnknown: false,
            expected: "This output monitors the remote stream."
        ),
        MonitorCaptionCase(
            label: "renderer only",
            facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "LSX", monitorArmed: false),
            volumeUnknown: true,
            expected: nil
        ),
        MonitorCaptionCase(
            label: "unmeasured beats topology caption",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap"),
            volumeUnknown: true,
            expected: "KA3 is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        ),
    ]

    @Test(arguments: monitorCaptionCases)
    func localMonitorCaptionFollowsTopologyAndUnknownVolume(_ c: MonitorCaptionCase) {
        #expect(
            OutputSinkChrome.localMonitorCaption(facts: c.facts, volumeUnknown: c.volumeUnknown) == c.expected,
            "\(c.label)"
        )
    }

    @Test func diagnosticsSummaryCopyHelpNamesOutput() {
        #expect(OutputSinkChrome.diagnosticsSummaryCopyHelp.contains("output"))
        #expect(!OutputSinkChrome.diagnosticsSummaryCopyHelp.contains("DAC mode"))
    }

    @Test(arguments: volumeCases)
    func setupVolumeLabelCoversDACAndRemote(_ c: VolumeCase) {
        #expect(
            OutputSinkChrome.setupVolumeLabel(
                showsDAC: c.showsDAC,
                dacMuted: c.dacMuted,
                dacPercent: c.dacPercent,
                dacMode: c.dacMode,
                showsRemote: c.showsRemote,
                remoteLoaded: c.remoteLoaded,
                remoteMuted: c.remoteMuted,
                remotePercent: c.remotePercent
            ) == c.expected,
            "\(c.label)"
        )
    }

    @Test(arguments: diagnosticsCases)
    func diagnosticsOutputLineCoversClientVolumeAndHog(_ c: DiagnosticsCase) {
        #expect(
            OutputSinkChrome.diagnosticsOutputLine(
                facts: c.facts,
                integerClient: c.integerClient,
                hardwareVolume: c.hardwareVolume,
                exclusive: c.exclusive
            ) == c.expected,
            "\(c.label)"
        )
    }
}
