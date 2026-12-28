import SwiftUI
import UniformTypeIdentifiers

private enum OutputProfileDisplay {
    static func scopeLabel(for profile: OutputProfile, activeEndpointKey: String?) -> String {
        if profile.endpointKey == nil {
            return "Shared"
        }
        if profile.endpointKey == activeEndpointKey {
            return "This output"
        }
        return "Other output"
    }

    static func summaryLabel(for profile: OutputProfile) -> String {
        guard profile.dspEnabled else {
            return "DSP Off"
        }
        var parts = ["DSP On"]
        if profile.effectiveToneEnabled {
            parts.append("PEQ")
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
        .sheet(isPresented: Binding(
            get: { inspectedProfileID != nil },
            set: { if !$0 { inspectedProfileID = nil } }
        )) {
            if let id = inspectedProfileID,
               let liveProfile = session.dsp.outputProfiles.first(where: { $0.id == id }) {
                ProfileSettingsInspectorView(session: session, profile: liveProfile)
            }
        }
        .sheet(isPresented: $showLiveInspector) {
            ProfileSettingsInspectorView(session: session, profile: nil)
        }
    }

    private var headerAccessory: some View {
        HStack(spacing: 6) {
            Text(activeProfile?.name ?? "Manual")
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
                Text(profile.name)
                    .font(.subheadline.weight(isActive ? .semibold : .regular))
                    .lineLimit(1)
                Text("\(OutputProfileDisplay.scopeLabel(for: profile, activeEndpointKey: session.activeOutputEndpointKey)) · \(OutputProfileDisplay.summaryLabel(for: profile))")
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
        .sheet(isPresented: Binding(
            get: { inspectedProfileID != nil },
            set: { if !$0 { inspectedProfileID = nil } }
        )) {
            if let id = inspectedProfileID,
               let liveProfile = session.dsp.outputProfiles.first(where: { $0.id == id }) {
                ProfileSettingsInspectorView(session: session, profile: liveProfile)
            }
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
                    Text(activeProfile?.name ?? "Manual")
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
                Text("Save a profile above or from the Profiles panel to auto-apply DSP, PEQ, crossfeed, and loudness per output.")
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
                    Text(profile.name)
                        .font(.body.weight(isActive ? .semibold : .regular))
                        .lineLimit(1)
                    if isActive {
                        DashboardCapsuleBadge(text: "Active", color: .accentColor, fillOpacity: 0.16)
                    }
                }
                Text("\(OutputProfileDisplay.scopeLabel(for: profile, activeEndpointKey: session.activeOutputEndpointKey)) · \(OutputProfileDisplay.summaryLabel(for: profile))")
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
        VStack(alignment: .leading, spacing: 10) {
            Text(title)
                .font(.headline)
            TextField("Profile name", text: $draftName)
                .textFieldStyle(.roundedBorder)
                .frame(width: 240)
                .focused($nameFieldFocused)
                .onAppear {
                    nameFieldFocused = true
                }
                .onSubmit {
                    if !OutputProfile.normalizedName(draftName).isEmpty {
                        onConfirm()
                    }
                }
            if showsBindToggle {
                Toggle("Bind to \(session.activeOutputDisplayName)", isOn: $draftBindToOutput)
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
            do {
                try data.write(to: url, options: .atomic)
                statusMessage = "Exported \(count) profile\(count == 1 ? "" : "s")."
                statusIsError = false
            } catch {
                statusMessage = "Export failed: \(error.localizedDescription)"
                statusIsError = true
            }
        }
    }

    private func importProfiles() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.json],
            message: "Import output profiles from a JSON file.",
            prompt: "Import"
        ) { url in
            do {
                let data = try Data(contentsOf: url)
                let count = try session.importOutputProfilesJSON(data)
                statusMessage = "Imported \(count) profile\(count == 1 ? "" : "s")."
                statusIsError = false
            } catch {
                statusMessage = "Import failed: \(error.localizedDescription)"
                statusIsError = true
            }
        }
    }
}

struct OutputProfileBarView: View {
    var session: StreamSession
    var routingLocked: Bool
    var onInspect: ((OutputProfile?) -> Void)?

    @State private var showSavePopover = false
    @State private var showRenamePopover = false
    @State private var draftName = ""
    @State private var draftBindToOutput = true
    @State private var duplicateMode = false
    @State private var targetProfileID: UUID?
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
            }
        }
        .onChange(of: showSavePopover) { _, isPresented in
            if !isPresented, !showRenamePopover {
                resetPopoverState()
            }
        }
        .onChange(of: showRenamePopover) { _, isPresented in
            if !isPresented, !showSavePopover {
                resetPopoverState()
            }
        }
        .onChange(of: session.activeOutputEndpointKey) { _, _ in
            showSavePopover = false
            showRenamePopover = false
        }
        .onChange(of: routingLocked) { _, _ in
            showSavePopover = false
            showRenamePopover = false
        }
    }

    private func resetPopoverState() {
        duplicateMode = false
        targetProfileID = nil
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
            help: "Auto-applies when switching to this output (DSP, upsampling, PEQ, Crossfeed, and Loudness)."
        ) {
            Text("None (manual)").tag(UUID?.none)
            if !available.bound.isEmpty {
                Section("This output") {
                    ForEach(available.bound) { profile in
                        Text(profile.name).tag(Optional(profile.id))
                    }
                }
            }
            if !available.portable.isEmpty {
                Section("Shared") {
                    ForEach(available.portable) { profile in
                        Text(profile.name).tag(Optional(profile.id))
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
                duplicateMode = false
                targetProfileID = nil
                draftName = session.suggestedOutputProfileName
                draftBindToOutput = true
                showSavePopover = true
            }
            .controlSize(.small)
            .infoHover("Save all current settings as a named profile.", title: "Save profile")
            .popover(isPresented: $showSavePopover) {
                namePopover(
                    title: duplicateMode ? "Duplicate profile" : "Save output profile",
                    confirmTitle: duplicateMode ? "Duplicate" : "Save",
                    showsBindToggle: true
                ) {
                    let saved: OutputProfile?
                    if duplicateMode {
                        guard let id = targetProfileID else {
                            showSavePopover = false
                            return
                        }
                        saved = session.duplicateOutputProfile(
                            id: id,
                            as: draftName,
                            bindToCurrentOutput: draftBindToOutput
                        )
                    } else {
                        saved = session.saveCurrentAsOutputProfile(
                            name: draftName,
                            bindToCurrentOutput: draftBindToOutput
                        )
                    }
                    if saved != nil {
                        showSavePopover = false
                    }
                } onCancel: {
                    showSavePopover = false
                }
            }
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
                        targetProfileID = profile.id
                        draftName = profile.name
                        showRenamePopover = true
                    }
                    Button("Duplicate as…") {
                        duplicateMode = true
                        targetProfileID = profile.id
                        draftName = OutputProfile.normalizedName("\(profile.name) copy")
                        draftBindToOutput = profile.endpointKey != nil
                        showSavePopover = true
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
                .popover(isPresented: $showRenamePopover) {
                    namePopover(
                        title: "Rename profile",
                        confirmTitle: "Rename",
                        showsBindToggle: false
                    ) {
                        guard let id = targetProfileID else {
                            showRenamePopover = false
                            return
                        }
                        session.renameOutputProfile(id: id, to: draftName)
                        showRenamePopover = false
                    } onCancel: {
                        showRenamePopover = false
                    }
                }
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
        VStack(alignment: .leading, spacing: 10) {
            Text(title)
                .font(.headline)
            TextField("Profile name", text: $draftName)
                .textFieldStyle(.roundedBorder)
                .frame(width: 240)
                .focused($nameFieldFocused)
                .onAppear {
                    nameFieldFocused = true
                }
                .onSubmit {
                    if !OutputProfile.normalizedName(draftName).isEmpty {
                        onConfirm()
                    }
                }
            if showsBindToggle {
                Toggle("Bind to \(session.activeOutputDisplayName)", isOn: $draftBindToOutput)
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
