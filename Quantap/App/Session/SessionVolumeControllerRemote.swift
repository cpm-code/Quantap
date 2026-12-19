import Foundation

extension SessionVolumeController {
    var remoteRendererVolumeRow: String {
        RemoteRendererVolumeChrome.rowCaption(
            percent: remoteRendererVolumePercent,
            muted: remoteRendererMuted
        )
    }

    var remoteRendererVolumeHelp: String {
        RemoteRendererVolumeChrome.help(rendererName: session.lan.selectedRenderer?.name ?? "")
    }

    func syncRemoteRendererVolumeFromSelection() {
        teardownBag.cancelTask(forKey: "remoteRendererVolumeRead")
        teardownBag.cancelTask(forKey: "remoteRendererVolumeWrite")
        teardownBag.cancelTask(forKey: "remoteRendererMuteWrite")
        remoteRendererVolumePercent = 100
        remoteRendererMuted = false
        remoteRendererVolumeLoaded = session?.isPreview == true
        guard let session, session.showsRemoteRendererVolume, !session.isPreview else { return }
        let task = Task { @MainActor [weak self] in
            guard let self else { return }
            await refreshRemoteRendererVolume()
        }
        teardownBag.replaceTask(task, forKey: "remoteRendererVolumeRead")
    }

    func setRemoteRendererVolume(_ percent: Int) {
        guard let session, session.showsRemoteRendererVolume else { return }
        remoteRendererVolumeLoaded = true
        let next = RenderingControl.clampPercent(percent)
        if remoteRendererVolumePercent != next {
            remoteRendererVolumePercent = next
        }
        if next > 0, remoteRendererMuted {
            remoteRendererMuted = false
            sendRemoteRendererMute(false)
        }
        scheduleRemoteRendererVolumeWrite(next)
    }

    func nudgeRemoteRendererVolume(_ steps: Int) {
        guard steps != 0, session?.showsRemoteRendererVolume == true, remoteRendererVolumeLoaded else { return }
        setRemoteRendererVolume(remoteRendererVolumePercent + steps)
    }

    func toggleRemoteRendererMute() {
        guard session?.showsRemoteRendererVolume == true else { return }
        remoteRendererMuted.toggle()
        sendRemoteRendererMute(remoteRendererMuted)
    }

    func panicMuteRemoteRenderer() {
        guard session?.showsRemoteRendererVolume == true else { return }
        remoteRendererMuted = true
        sendRemoteRendererMute(true)
    }

    func refreshRemoteRendererVolume() async {
        guard let url = selectedRemoteRenderingControlURL() else { return }
        let targetID = session.lan.selectedRenderer?.id
        async let volumeResult: Result<Int, Error> = {
            do {
                return try await .success(RenderingControl.getVolume(controlURL: url))
            } catch {
                return .failure(error)
            }
        }()
        async let muteResult: Result<Bool, Error> = {
            do {
                return try await .success(RenderingControl.getMute(controlURL: url))
            } catch {
                return .failure(error)
            }
        }()
        let (volume, muted) = await (volumeResult, muteResult)
        guard !Task.isCancelled, session.lan.selectedRenderer?.id == targetID else { return }
        switch volume {
        case .success(let nextVolume):
            remoteRendererVolumePercent = nextVolume
            remoteRendererVolumeLoaded = true
        case .failure(let error):
            if !AVTransport.isCancellationError(error) {
                session.log(.stream, "Renderer volume read failed: \(error.localizedDescription)")
            }
        }
        switch muted {
        case .success(let nextMuted):
            remoteRendererMuted = nextMuted
        case .failure(let error):
            if !AVTransport.isCancellationError(error) {
                session.log(.stream, "Renderer mute read failed: \(error.localizedDescription)")
            }
        }
    }

    private func selectedRemoteRenderingControlURL() -> URL? {
        guard session.showsRemoteRendererVolume,
              let url = session.lan.selectedRenderer?.renderingControlURL,
              url.scheme != "quantap" else { return nil }
        return url
    }

    private func scheduleRemoteRendererVolumeWrite(_ percent: Int) {
        guard !session.isPreview else { return }
        let task = Task { @MainActor [weak self] in
            let result = await SessionExecutionControl.active.wait(timeout: 80_000_000)
            guard result != .cancelled, let self else { return }
            await writeRemoteRendererVolume(percent)
        }
        teardownBag.replaceTask(task, forKey: "remoteRendererVolumeWrite")
    }

    private func writeRemoteRendererVolume(_ percent: Int) async {
        guard let url = selectedRemoteRenderingControlURL() else { return }
        let targetID = session.lan.selectedRenderer?.id
        do {
            try await RenderingControl.setVolume(controlURL: url, percent: percent)
            guard !Task.isCancelled, session.lan.selectedRenderer?.id == targetID else { return }
            await refreshRemoteRendererVolume()
        } catch {
            if AVTransport.isCancellationError(error) { return }
            session.log(.stream, "Renderer volume set failed: \(error.localizedDescription)")
            await refreshRemoteRendererVolume()
        }
    }

    private func sendRemoteRendererMute(_ muted: Bool) {
        guard !session.isPreview, let url = selectedRemoteRenderingControlURL() else { return }
        let targetID = session.lan.selectedRenderer?.id
        let task = Task { @MainActor [weak self] in
            guard let self else { return }
            do {
                try await RenderingControl.setMute(controlURL: url, muted: muted)
                guard !Task.isCancelled, session.lan.selectedRenderer?.id == targetID else { return }
                await refreshRemoteRendererVolume()
            } catch {
                if AVTransport.isCancellationError(error) { return }
                session.log(.stream, "Renderer mute set failed: \(error.localizedDescription)")
                await refreshRemoteRendererVolume()
            }
        }
        teardownBag.replaceTask(task, forKey: "remoteRendererMuteWrite")
    }
}
