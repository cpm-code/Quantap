import SwiftUI

enum OutputProfileDisplay {
    static func scopeLabel(for profile: OutputProfile, activeEndpointKey: String?) -> String {
        if profile.endpointKey == nil {
            return loc("Shared")
        }
        if profile.endpointKey == activeEndpointKey {
            return loc("This output")
        }
        return loc("Other output")
    }

    @MainActor
    static func displayName(for profile: OutputProfile, session: StreamSession) -> String {
        guard profile.dspEnabled, profile.effectiveToneEnabled else { return profile.name }
        let badge = toneBadge(for: profile, session: session)
        let alreadyTagged = profile.name.hasSuffix("· \(badge)") || profile.name.hasSuffix("(\(badge))") || profile.name.contains(" · \(badge) ")
        if alreadyTagged { return profile.name }
        var base = profile.name
        for oldBadge in ["PEQ", "GEQ", "IR"] where base.hasSuffix(" · \(oldBadge)") {
            base = String(base.dropLast(" · \(oldBadge)".count))
            break
        }
        return "\(base) · \(badge)"
    }

    @MainActor
    static func toneBadge(for profile: OutputProfile, session: StreamSession) -> String {
        profile.customToneCurve?.shortBadge ?? profile.toneConfigID.flatMap { session.peqConfig(id: $0)?.curve.shortBadge } ?? "PEQ"
    }

    static func summaryLabel(for profile: OutputProfile, toneBadge: String = "PEQ") -> String {
        guard profile.dspEnabled else {
            return loc("DSP Off")
        }
        var parts = [loc("DSP On")]
        if profile.effectiveToneEnabled {
            parts.append(toneBadge)
        }
        if profile.crossfeedCode > 0 {
            parts.append(loc("Crossfeed"))
        } else if (profile.extendedSettings?["dsp.binaural.code"]?.intValue ?? 0) > 0 {
            parts.append("HRTF")
        }
        if profile.loudnessEnabled {
            parts.append(loc("Loudness"))
        }
        return parts.joined(separator: " · ")
    }
}

struct OutputProfileBarView: View {
    private enum NamePopoverKind: Identifiable, Equatable {
        case save
        case duplicate(UUID)
        case rename(UUID)

        var id: String {
            switch self {
            case .save: "save"
            case .duplicate(let id): "duplicate-\(id.uuidString)"
            case .rename(let id): "rename-\(id.uuidString)"
            }
        }
    }

    var session: StreamSession
    var routingLocked: Bool
    var onInspect: ((OutputProfile?) -> Void)?

    @State private var activePopover: NamePopoverKind?
    @State private var draftName = ""
    @State private var draftBindToOutput = true
    @FocusState private var nameFieldFocused: Bool

    private var activeProfile: OutputProfile? {
        session.activeOutputProfile
    }

    private var isModified: Bool {
        session.isActiveOutputProfileModified
    }

    private var available: (bound: [OutputProfile], portable: [OutputProfile]) {
        session.profilesForActiveOutput()
    }

    var body: some View {
        Group {
            if session.activeOutputEndpointKey != nil {
                ViewThatFits(in: .horizontal) {
                    HStack(alignment: .center, spacing: 8) {
                        profilePicker
                        if isModified {
                            DashboardCapsuleBadge(text: loc("Modified"), color: .orange, fillOpacity: 0.18)
                        }
                        profileActions
                        Spacer(minLength: 8)
                        activeOutputChip
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        HStack(alignment: .center, spacing: 8) {
                            profilePicker
                            if isModified {
                                DashboardCapsuleBadge(text: loc("Modified"), color: .orange, fillOpacity: 0.18)
                            }
                            Spacer(minLength: 4)
                            activeOutputChip
                        }
                        profileActions
                    }
                }
                .disabled(routingLocked)
                .popover(item: $activePopover) { kind in
                    switch kind {
                    case .save:
                        namePopover(
                            title: loc("Save output profile"),
                            confirmTitle: loc("Save"),
                            showsBindToggle: true
                        ) {
                            if session.saveCurrentAsOutputProfile(
                                name: draftName,
                                bindToCurrentOutput: draftBindToOutput
                            ) != nil {
                                activePopover = nil
                            }
                        } onCancel: {
                            activePopover = nil
                        }
                    case .duplicate(let id):
                        namePopover(
                            title: loc("Duplicate profile"),
                            confirmTitle: loc("Duplicate"),
                            showsBindToggle: true
                        ) {
                            if session.duplicateOutputProfile(
                                id: id,
                                as: draftName,
                                bindToCurrentOutput: draftBindToOutput
                            ) != nil {
                                activePopover = nil
                            }
                        } onCancel: {
                            activePopover = nil
                        }
                    case .rename(let id):
                        namePopover(
                            title: loc("Rename profile"),
                            confirmTitle: loc("Rename"),
                            showsBindToggle: false
                        ) {
                            session.renameOutputProfile(id: id, to: draftName)
                            activePopover = nil
                        } onCancel: {
                            activePopover = nil
                        }
                    }
                }
            }
        }
        .onChange(of: activePopover) { _, kind in
            if kind == nil {
                resetPopoverState()
            }
        }
        .onChange(of: session.activeOutputEndpointKey) { _, _ in
            activePopover = nil
        }
        .onChange(of: routingLocked) { _, _ in
            activePopover = nil
        }
    }

    private func resetPopoverState() {
        draftName = ""
        draftBindToOutput = true
    }

    private var profilePicker: some View {
        QuantapLabeledMenuPicker(
            title: loc("Profile"),
            selection: Binding(
                get: { activeProfile?.id },
                set: { id in
                    let picked = id.flatMap { target in session.dsp.outputProfiles.first { $0.id == target } }
                    session.selectOutputProfile(picked)
                }
            ),
            help: loc("Auto-applies when switching to this output (DSP, upsampling, EQ, Crossfeed, and Loudness).")
        ) {
            Text("None (manual)").tag(UUID?.none)
            if !available.bound.isEmpty {
                Section("This output") {
                    ForEach(available.bound) { profile in
                        Text(OutputProfileDisplay.displayName(for: profile, session: session)).tag(Optional(profile.id))
                    }
                }
            }
            if !available.portable.isEmpty {
                Section("Shared") {
                    ForEach(available.portable) { profile in
                        Text(OutputProfileDisplay.displayName(for: profile, session: session)).tag(Optional(profile.id))
                    }
                }
            }
        }
        .controlSize(.small)
    }

    private var profileActions: some View {
        HStack(spacing: 6) {
            if activeProfile != nil, isModified {
                Button("Update") {
                    session.updateActiveOutputProfileFromLive()
                }
                .controlSize(.small)
                .infoHover(loc("Save current DSP tweaks into the active profile."), title: loc("Update profile"))
            }
            Button("Save…") {
                draftName = session.suggestedOutputProfileName
                draftBindToOutput = true
                activePopover = .save
            }
            .controlSize(.small)
            .infoHover(loc("Save all current settings as a named profile."), title: loc("Save profile"))
            if let onInspect {
                Button {
                    onInspect(activeProfile)
                } label: {
                    Image(systemName: "list.bullet.rectangle")
                }
                .controlSize(.small)
                .infoHover(loc("Inspect all settings in this profile (or live settings if Manual)."), title: loc("Inspect settings"))
                .accessibilityLabel("Inspect settings")
            }
            if let profile = activeProfile {
                Menu {
                    Button("Rename…") {
                        draftName = profile.name
                        activePopover = .rename(profile.id)
                    }
                    Button("Duplicate as…") {
                        draftName = OutputProfile.normalizedName("\(profile.name) copy")
                        draftBindToOutput = profile.endpointKey != nil
                        activePopover = .duplicate(profile.id)
                    }
                    Divider()
                    Button("Delete", role: .destructive) {
                        session.deleteOutputProfile(id: profile.id)
                    }
                } label: {
                    Image(systemName: "ellipsis.circle")
                        .font(.caption)
                }
                .menuStyle(.borderlessButton)
                .fixedSize()
                .accessibilityLabel("Profile options")
            }
        }
    }

    private var activeOutputChip: some View {
        Label(
            session.activeOutputDisplayName,
            systemImage: session.showsDAC ? DashboardSymbol.dac : DashboardSymbol.remoteRenderer
        )
        .font(.caption)
        .foregroundStyle(.secondary)
        .lineLimit(1)
        .padding(.horizontal, 8)
        .padding(.vertical, 3)
        .background(
            Capsule(style: .continuous)
                .fill(.quaternary.opacity(0.45))
        )
    }

    private func namePopover(
        title: String,
        confirmTitle: String,
        showsBindToggle: Bool,
        onConfirm: @escaping () -> Void,
        onCancel: @escaping () -> Void
    ) -> some View {
        OutputProfileNamePopover(
            title: title,
            confirmTitle: confirmTitle,
            bindOutputName: showsBindToggle ? session.activeOutputDisplayName : nil,
            draftName: $draftName,
            draftBindToOutput: $draftBindToOutput,
            nameFieldFocused: $nameFieldFocused,
            onConfirm: onConfirm,
            onCancel: onCancel
        )
    }
}

struct OutputProfileInspectorSheet: View {
    var session: StreamSession
    @Binding var inspectedProfileID: UUID?

    var body: some View {
        if let id = inspectedProfileID,
           let liveProfile = session.dsp.outputProfiles.first(where: { $0.id == id }) {
            ProfileSettingsInspectorView(session: session, profile: liveProfile)
        } else {
            VStack(spacing: 12) {
                Text("Profile was deleted.").foregroundStyle(.secondary)
                Button("Done") { inspectedProfileID = nil }
            }
            .padding(24)
        }
    }
}

struct OutputProfileNamePopover: View {
    let title: String
    let confirmTitle: String
    let bindOutputName: String?
    @Binding var draftName: String
    @Binding var draftBindToOutput: Bool
    var nameFieldFocused: FocusState<Bool>.Binding
    let onConfirm: () -> Void
    let onCancel: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title).font(.headline)
            TextField("Profile name", text: $draftName)
                .textFieldStyle(.roundedBorder)
                .frame(width: 240)
                .focused(nameFieldFocused)
                .onAppear { nameFieldFocused.wrappedValue = true }
                .onSubmit {
                    if !OutputProfile.normalizedName(draftName).isEmpty { onConfirm() }
                }
            if let bindOutputName {
                Toggle("Bind to \(bindOutputName)", isOn: $draftBindToOutput)
                    .toggleStyle(.checkbox)
                    .font(.caption)
            }
            HStack {
                Spacer()
                Button("Cancel", role: .cancel, action: onCancel)
                Button(confirmTitle, action: onConfirm)
                    .keyboardShortcut(.defaultAction)
                    .disabled(OutputProfile.normalizedName(draftName).isEmpty)
            }
        }
        .padding(12)
    }
}
