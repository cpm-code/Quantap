import SwiftUI
import UniformTypeIdentifiers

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
            Text(activeProfile.map { OutputProfileDisplay.displayName(for: $0, session: session) } ?? loc("Manual"))
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(1)
            if session.isActiveOutputProfileModified {
                DashboardCapsuleBadge(text: loc("Modified"), color: .orange, fillOpacity: 0.18)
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
                DashboardCapsuleBadge(text: loc("Active"), color: .accentColor, fillOpacity: 0.16)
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
            .infoHover(loc("Inspect all settings stored in \(profile.name)."), title: loc("Inspect profile"))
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
                    Text(activeProfile.map { OutputProfileDisplay.displayName(for: $0, session: session) } ?? loc("Manual"))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if session.isActiveOutputProfileModified {
                    DashboardCapsuleBadge(text: loc("Modified"), color: .orange, fillOpacity: 0.18)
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
                        title: loc("Save output profile"),
                        confirmTitle: loc("Save"),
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
                        DashboardCapsuleBadge(text: loc("Active"), color: .accentColor, fillOpacity: 0.16)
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
                    title: loc("Rename profile"),
                    confirmTitle: loc("Rename"),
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
                    title: loc("Duplicate profile"),
                    confirmTitle: loc("Duplicate"),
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
            message: loc("Export all saved output profiles as JSON."),
            prompt: loc("Export")
        ) { url in
            guard let data = session.exportOutputProfilesJSON() else {
                statusMessage = loc("Failed to encode output profiles.")
                statusIsError = true
                return
            }
            Task { @MainActor in
                let writeError: Error? = await runDetachedCancellable(priority: .userInitiated) {
                    do { try data.write(to: url, options: .atomic); return nil } catch { return error }
                }
                statusIsError = writeError != nil
                statusMessage = writeError.map { loc("Export failed: \($0.localizedDescription)") }
                    ?? (count == 1
                        ? loc("Exported 1 profile.")
                        : loc("Exported \(count) profiles."))
            }
        }
    }

    private func importProfiles() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.json],
            message: loc("Import output profiles from a JSON file."),
            prompt: loc("Import")
        ) { url in
            let maxBytes = Self.maxImportBytes
            Task { @MainActor in
                let readResult: Result<Data, Error> = await runDetachedCancellable(priority: .userInitiated) {
                    let tooLarge = NSError(
                        domain: "com.quantap.profiles",
                        code: 1,
                        userInfo: [NSLocalizedDescriptionKey: loc("File exceeds 4 MB limit.")]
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
                    statusMessage = count == 1
                        ? loc("Imported 1 profile.")
                        : loc("Imported \(count) profiles.")
                    statusIsError = false
                } catch {
                    statusMessage = loc("Import failed: \(error.localizedDescription)")
                    statusIsError = true
                }
            }
        }
    }
}
