import SwiftUI
import UniformTypeIdentifiers

enum OutputProfileDisplay {
    static func scopeLabel(for profile: OutputProfile, activeEndpointKey: String?) -> String {
        if profile.endpointKey == nil {
            return "Shared"
        }
        if profile.endpointKey == activeEndpointKey {
            return "This output"
        }
        return "Other output"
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
            return "DSP Off"
        }
        var parts = ["DSP On"]
        if profile.effectiveToneEnabled {
            parts.append(toneBadge)
        }
        if profile.crossfeedCode > 0 {
            parts.append("Crossfeed")
        }
        if profile.loudnessEnabled {
            parts.append("Loudness")
        }
        return parts.joined(separator: " · ")
    }
}

struct ProfilesPanel: View {
    var session: StreamSession
    @State private var inspectedProfileID: UUID?
    @State private var showLiveInspector = false

    private var routingLocked: Bool {
        BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
    }

    private var activeProfile: OutputProfile? {
        session.activeOutputProfile
    }

    var body: some View {
        DashboardPanel(
            .profiles,
            title: DashboardPanelID.profiles.displayName,
            systemImage: DashboardSymbol.profiles,
            defaultExpanded: false,
            accessory: { headerAccessory },
            toolbar: { EmptyView() }
        ) {
            VStack(alignment: .leading, spacing: 10) {
                if session.activeOutputEndpointKey != nil {
                    OutputProfileBarView(
                        session: session,
                        routingLocked: routingLocked,
                        onInspect: { target in
                            if let target {
                                inspectedProfileID = target.id
                            } else {
                                showLiveInspector = true
                            }
                        }
                    )
                } else {
                    Text("Select a local DAC or remote renderer in Outputs to bind or auto-apply a profile.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if !session.dsp.outputProfiles.isEmpty {
                    savedProfilesSection
                }
            }
            .dashboardSnap()
        }
        .onChange(of: session.dsp.outputProfiles) { _, profiles in
            if let id = inspectedProfileID, !profiles.contains(where: { $0.id == id }) { inspectedProfileID = nil }
        }
        .sheet(isPresented: Binding(get: { inspectedProfileID != nil }, set: { if !$0 { inspectedProfileID = nil } })) {
            OutputProfileInspectorSheet(session: session, inspectedProfileID: $inspectedProfileID)
        }
        .sheet(isPresented: $showLiveInspector) {
            ProfileSettingsInspectorView(session: session, profile: nil)
        }
    }

    private var headerAccessory: some View {
        HStack(spacing: 6) {
            Text(activeProfile.map { OutputProfileDisplay.displayName(for: $0, session: session) } ?? "Manual")
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(1)
            if session.isActiveOutputProfileModified {
                DashboardCapsuleBadge(text: "Modified", color: .orange, fillOpacity: 0.18)
            }
        }
    }

    private var savedProfilesSection: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Saved profiles")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            VStack(alignment: .leading, spacing: 6) {
                ForEach(Array(session.dsp.outputProfiles.enumerated()), id: \.element.id) { index, profile in
                    if index > 0 {
                        Divider()
                    }
                    savedProfileRow(profile)
                }
            }
            .padding(10)
            .overlay(
                RoundedRectangle(cornerRadius: 8)
                    .strokeBorder(.separator, lineWidth: 1)
            )
        }
    }

    private func savedProfileRow(_ profile: OutputProfile) -> some View {
        let isActive = activeProfile?.id == profile.id
        return HStack(alignment: .center, spacing: 8) {
            VStack(alignment: .leading, spacing: 2) {
                Text(OutputProfileDisplay.displayName(for: profile, session: session))
                    .font(.subheadline.weight(isActive ? .semibold : .regular))
                    .lineLimit(1)
                Text("\(OutputProfileDisplay.scopeLabel(for: profile, activeEndpointKey: session.activeOutputEndpointKey)) · \(OutputProfileDisplay.summaryLabel(for: profile, toneBadge: OutputProfileDisplay.toneBadge(for: profile, session: session)))")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            Spacer(minLength: 8)
            if isActive {
                DashboardCapsuleBadge(text: "Active", color: .accentColor, fillOpacity: 0.16)
            } else if session.activeOutputEndpointKey != nil {
                Button("Apply") {
                    session.selectOutputProfile(profile)
                }
                .controlSize(.small)
                .disabled(routingLocked)
            }
            Button {
                inspectedProfileID = profile.id
            } label: {
                Image(systemName: "list.bullet.rectangle")
                    .font(.caption)
            }
            .buttonStyle(.borderless)
            .infoHover("Inspect all settings stored in \(profile.name).", title: "Inspect profile")
            .accessibilityLabel("Inspect \(profile.name)")
            Button(role: .destructive) {
                session.deleteOutputProfile(id: profile.id)
            } label: {
                Image(systemName: "trash")
                    .font(.caption)
            }
            .buttonStyle(.borderless)
            .disabled(routingLocked)
            .accessibilityLabel("Delete \(profile.name)")
        }
    }
}

struct SetupProfilesTab: View {
    var session: StreamSession

    @State private var showSavePopover = false
    @State private var showRenamePopover = false
    @State private var showDuplicatePopover = false
    @State private var targetProfileID: UUID?
    @State private var draftName = ""
    @State private var draftBindToOutput = true
    @State private var statusMessage: String?
    @State private var statusIsError = false
    @State private var inspectedProfileID: UUID?
    @State private var showLiveInspector = false
    @FocusState private var nameFieldFocused: Bool

    private var routingLocked: Bool {
        BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
    }

    private var activeProfile: OutputProfile? {
        session.activeOutputProfile
    }

    var body: some View {
        Form {
            activeOutputSection
            savedProfilesSection
        }
        .formStyle(.grouped)
        .onChange(of: showSavePopover) { _, shown in
            if !shown, !showRenamePopover, !showDuplicatePopover { resetDraft() }
        }
        .onChange(of: showRenamePopover) { _, shown in
            if !shown, !showSavePopover, !showDuplicatePopover { resetDraft() }
        }
        .onChange(of: showDuplicatePopover) { _, shown in
            if !shown, !showSavePopover, !showRenamePopover { resetDraft() }
        }
        .onChange(of: session.dsp.outputProfiles) { _, profiles in
            if let id = inspectedProfileID, !profiles.contains(where: { $0.id == id }) { inspectedProfileID = nil }
        }
        .sheet(isPresented: Binding(get: { inspectedProfileID != nil }, set: { if !$0 { inspectedProfileID = nil } })) {
            OutputProfileInspectorSheet(session: session, inspectedProfileID: $inspectedProfileID)
        }
        .sheet(isPresented: $showLiveInspector) {
            ProfileSettingsInspectorView(session: session, profile: nil)
        }
    }

    private func resetDraft() {
        targetProfileID = nil
        draftName = ""
        draftBindToOutput = true
    }

    private var activeOutputSection: some View {
        Section("Active Output") {
            HStack(alignment: .center, spacing: 8) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(session.activeOutputDisplayName)
                        .font(.body.weight(.medium))
                    Text(activeProfile.map { OutputProfileDisplay.displayName(for: $0, session: session) } ?? "Manual")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if session.isActiveOutputProfileModified {
                    DashboardCapsuleBadge(text: "Modified", color: .orange, fillOpacity: 0.18)
                }
                Spacer(minLength: 8)
            }
            HStack(spacing: 8) {
                Button("Save current…") {
                    draftName = session.suggestedOutputProfileName
                    draftBindToOutput = true
                    showSavePopover = true
                }
                .disabled(routingLocked || session.activeOutputEndpointKey == nil)
                .popover(isPresented: $showSavePopover) {
                    namePopover(
                        title: "Save output profile",
                        confirmTitle: "Save",
                        showsBindToggle: true
                    ) {
                        if session.saveCurrentAsOutputProfile(
                            name: draftName,
                            bindToCurrentOutput: draftBindToOutput
                        ) != nil {
                            showSavePopover = false
                        }
                    } onCancel: {
                        showSavePopover = false
                    }
                }
                Button("Export…") {
                    exportProfiles()
                }
                .disabled(session.dsp.outputProfiles.isEmpty)
                Button("Import…") {
                    importProfiles()
                }
                .disabled(routingLocked)
                Button("Inspect live…") {
                    showLiveInspector = true
                }
                Spacer(minLength: 0)
            }
            if let statusMessage {
                Text(statusMessage)
                    .font(.caption)
                    .foregroundStyle(statusIsError ? Color.red : Color.secondary)
            }
        }
    }

    private var savedProfilesSection: some View {
        Section("Saved Profiles (\(session.dsp.outputProfiles.count))") {
            if session.dsp.outputProfiles.isEmpty {
                Text("Save a profile above or from the Profiles panel to auto-apply DSP, EQ, crossfeed, and loudness per output.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                ForEach(session.dsp.outputProfiles) { profile in
                    profileRow(profile)
                }
            }
        }
    }

    private func profileRow(_ profile: OutputProfile) -> some View {
        let isActive = activeProfile?.id == profile.id
        return HStack(alignment: .center, spacing: 8) {
            VStack(alignment: .leading, spacing: 2) {
                HStack(spacing: 6) {
                    Text(OutputProfileDisplay.displayName(for: profile, session: session))
                        .font(.body.weight(isActive ? .semibold : .regular))
                        .lineLimit(1)
                    if isActive {
                        DashboardCapsuleBadge(text: "Active", color: .accentColor, fillOpacity: 0.16)
                    }
                }
                Text("\(OutputProfileDisplay.scopeLabel(for: profile, activeEndpointKey: session.activeOutputEndpointKey)) · \(OutputProfileDisplay.summaryLabel(for: profile, toneBadge: OutputProfileDisplay.toneBadge(for: profile, session: session)))")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            Spacer(minLength: 8)
            if !isActive, session.activeOutputEndpointKey != nil {
                Button("Apply") {
                    session.selectOutputProfile(profile)
                }
                .controlSize(.small)
                .disabled(routingLocked)
            }
            Menu {
                Button("Inspect…") {
                    inspectedProfileID = profile.id
                }
                Button("Rename…") {
                    targetProfileID = profile.id
                    draftName = profile.name
                    showRenamePopover = true
                }
                Button("Duplicate…") {
                    targetProfileID = profile.id
                    draftName = OutputProfile.normalizedName("\(profile.name) copy")
                    draftBindToOutput = profile.endpointKey != nil
                    showDuplicatePopover = true
                }
                if profile.endpointKey != nil {
                    Button("Make Shared") {
                        session.rebindOutputProfile(id: profile.id, toEndpointKey: nil)
                    }
                }
                if let key = session.activeOutputEndpointKey, profile.endpointKey != key {
                    Button("Bind to \(session.activeOutputDisplayName)") {
                        session.rebindOutputProfile(id: profile.id, toEndpointKey: key)
                    }
                }
                Divider()
                Button("Delete", role: .destructive) {
                    session.deleteOutputProfile(id: profile.id)
                }
            } label: {
                Image(systemName: "ellipsis.circle")
                    .font(.body)
            }
            .menuStyle(.borderlessButton)
            .fixedSize()
            .disabled(routingLocked)
            .accessibilityLabel("Options for \(profile.name)")
            .popover(isPresented: Binding(
                get: { showRenamePopover && targetProfileID == profile.id },
                set: { if !$0 { showRenamePopover = false } }
            )) {
                namePopover(
                    title: "Rename profile",
                    confirmTitle: "Rename",
                    showsBindToggle: false
                ) {
                    session.renameOutputProfile(id: profile.id, to: draftName)
                    showRenamePopover = false
                } onCancel: {
                    showRenamePopover = false
                }
            }
            .popover(isPresented: Binding(
                get: { showDuplicatePopover && targetProfileID == profile.id },
                set: { if !$0 { showDuplicatePopover = false } }
            )) {
                namePopover(
                    title: "Duplicate profile",
                    confirmTitle: "Duplicate",
                    showsBindToggle: session.activeOutputEndpointKey != nil
                ) {
                    if session.duplicateOutputProfile(
                        id: profile.id,
                        as: draftName,
                        bindToCurrentOutput: draftBindToOutput && session.activeOutputEndpointKey != nil
                    ) != nil {
                        showDuplicatePopover = false
                    }
                } onCancel: {
                    showDuplicatePopover = false
                }
            }
        }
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

    private static let maxImportBytes = 4 * 1_024 * 1_024

    private func exportProfiles() {
        let count = session.dsp.outputProfiles.count
        QuantapFilePanel.saveFile(
            name: "Quantap-Profiles.json",
            allowedContentTypes: [.json],
            message: "Export all saved output profiles as JSON.",
            prompt: "Export"
        ) { url in
            guard let data = session.exportOutputProfilesJSON() else {
                statusMessage = "Failed to encode output profiles."
                statusIsError = true
                return
            }
            Task { @MainActor in
                let writeError: Error? = await runDetachedCancellable(priority: .userInitiated) {
                    do { try data.write(to: url, options: .atomic); return nil } catch { return error }
                }
                statusIsError = writeError != nil
                statusMessage = writeError.map { "Export failed: \($0.localizedDescription)" }
                    ?? "Exported \(count) profile\(count == 1 ? "" : "s")."
            }
        }
    }

    private func importProfiles() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.json],
            message: "Import output profiles from a JSON file.",
            prompt: "Import"
        ) { url in
            let maxBytes = Self.maxImportBytes
            Task { @MainActor in
                let readResult: Result<Data, Error> = await runDetachedCancellable(priority: .userInitiated) {
                    let tooLarge = NSError(
                        domain: "com.quantap.profiles",
                        code: 1,
                        userInfo: [NSLocalizedDescriptionKey: "File exceeds 4 MB limit."]
                    )
                    do {
                        let resolvedURL = url.resolvingSymlinksInPath()
                        let attrs = try FileManager.default.attributesOfItem(atPath: resolvedURL.path)
                        if let size = attrs[.size] as? Int, size > maxBytes { return .failure(tooLarge) }
                        let data = try Data(contentsOf: resolvedURL, options: .mappedIfSafe)
                        return data.count > maxBytes ? .failure(tooLarge) : .success(data)
                    } catch {
                        return .failure(error)
                    }
                }
                do {
                    let count = try session.importOutputProfilesJSON(readResult.get())
                    statusMessage = "Imported \(count) profile\(count == 1 ? "" : "s")."
                    statusIsError = false
                } catch {
                    statusMessage = "Import failed: \(error.localizedDescription)"
                    statusIsError = true
                }
            }
        }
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
                            DashboardCapsuleBadge(text: "Modified", color: .orange, fillOpacity: 0.18)
                        }
                        profileActions
                        Spacer(minLength: 8)
                        activeOutputChip
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        HStack(alignment: .center, spacing: 8) {
                            profilePicker
                            if isModified {
                                DashboardCapsuleBadge(text: "Modified", color: .orange, fillOpacity: 0.18)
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
                            title: "Save output profile",
                            confirmTitle: "Save",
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
                            title: "Duplicate profile",
                            confirmTitle: "Duplicate",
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
                            title: "Rename profile",
                            confirmTitle: "Rename",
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
            title: "Profile",
            selection: Binding(
                get: { activeProfile?.id },
                set: { id in
                    let picked = id.flatMap { target in session.dsp.outputProfiles.first { $0.id == target } }
                    session.selectOutputProfile(picked)
                }
            ),
            help: "Auto-applies when switching to this output (DSP, upsampling, EQ, Crossfeed, and Loudness)."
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
                .infoHover("Save current DSP tweaks into the active profile.", title: "Update profile")
            }
            Button("Save…") {
                draftName = session.suggestedOutputProfileName
                draftBindToOutput = true
                activePopover = .save
            }
            .controlSize(.small)
            .infoHover("Save all current settings as a named profile.", title: "Save profile")
            if let onInspect {
                Button {
                    onInspect(activeProfile)
                } label: {
                    Image(systemName: "list.bullet.rectangle")
                }
                .controlSize(.small)
                .infoHover("Inspect all settings in this profile (or live settings if Manual).", title: "Inspect settings")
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

private struct OutputProfileInspectorSheet: View {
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

private struct OutputProfileNamePopover: View {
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
