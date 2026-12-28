import Foundation

extension SessionVolumeController {
    var remoteRendererVolumeRow: String {
        RemoteRendererVolumeChrome.rowCaption(
            percent: remoteRendererVolumePercent,
            muted: remoteRendererMuted,
            loaded: remoteRendererVolumeLoaded
        )
    }

    var remoteRendererVolumeHelp: String {
        RemoteRendererVolumeChrome.help(rendererName: session?.lan.selectedRenderer?.name ?? "")
    }

    func syncRemoteRendererVolumeFromSelection() {
        remoteVolumeReadTask.cancel()
        remoteVolumeWriteTask.cancel()
        desiredRemoteVolume = RemoteVolumeDesired()
        remoteRendererVolumePercent = 100
        remoteRendererMuted = false
        remoteRendererVolumeLoaded = session?.isPreview == true
        guard let session, session.showsRemoteRendererVolume, !session.isPreview else { return }
        remoteVolumeReadTask.run { [weak self] _ in
            guard let self else { return }
            await refreshRemoteRendererVolume()
        }
    }

    func setRemoteRendererVolume(_ percent: Int) {
        guard let session, session.showsRemoteRendererVolume else { return }
        remoteRendererVolumeLoaded = true
        let next = RenderingControl.clampPercent(percent)
        if remoteRendererVolumePercent != next {
            remoteRendererVolumePercent = next
        }
        let unmute = next > 0 && remoteRendererMuted
        desiredRemoteVolume.percent = next
        if unmute {
            remoteRendererMuted = false
            desiredRemoteVolume.muted = false
        }
        scheduleRemoteRendererWrite(debounce: true)
    }

    func nudgeRemoteRendererVolume(_ steps: Int) {
        guard steps != 0, session?.showsRemoteRendererVolume == true, remoteRendererVolumeLoaded else { return }
        setRemoteRendererVolume(remoteRendererVolumePercent + steps)
    }

    func toggleRemoteRendererMute() {
        guard session?.showsRemoteRendererVolume == true, remoteRendererVolumeLoaded else { return }
        remoteRendererMuted.toggle()
        desiredRemoteVolume.muted = remoteRendererMuted
        scheduleRemoteRendererWrite(debounce: false)
    }

    func panicMuteRemoteRenderer() {
        guard session?.showsRemoteRendererVolume == true else { return }
        remoteRendererMuted = true
        desiredRemoteVolume = RemoteVolumeDesired(percent: nil, muted: true)
        scheduleRemoteRendererWrite(debounce: false)
    }

    @discardableResult
    func refreshRemoteRendererVolume() async -> Bool {
        guard let session, let url = selectedRemoteRenderingControlURL() else { return false }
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
        guard !Task.isCancelled, let session = self.session, session.lan.selectedRenderer?.id == targetID else { return false }
        var volumeOK = false
        var muteOK = false
        switch volume {
        case .success(let nextVolume):
            remoteRendererVolumePercent = nextVolume
            volumeOK = true
        case .failure(let error):
            if !AVTransport.isCancellationError(error) {
                session.log(.stream, "Renderer volume read failed: \(error.localizedDescription)")
            }
        }
        switch muted {
        case .success(let nextMuted):
            remoteRendererMuted = nextMuted
            muteOK = true
        case .failure(let error):
            if !AVTransport.isCancellationError(error) {
                session.log(.stream, "Renderer mute read failed: \(error.localizedDescription)")
            }
        }
        remoteRendererVolumeLoaded = volumeOK && muteOK
        return volumeOK && muteOK
    }

    private func selectedRemoteRenderingControlURL() -> URL? {
        guard let session,
              session.showsRemoteRendererVolume,
              let url = session.lan.selectedRenderer?.renderingControlURL,
              url.scheme != "quantap" else { return nil }
        return url
    }

    private func scheduleRemoteRendererWrite(debounce: Bool) {
        guard session?.isPreview == false, selectedRemoteRenderingControlURL() != nil else { return }
        remoteVolumeWriteTask.run { [weak self] token in
            if debounce {
                let result = await SessionExecutionControl.active.wait(timeout: 80_000_000)
                guard result != .cancelled else { return }
            }
            guard let self, remoteVolumeWriteTask.isCurrent(token) else { return }
            let desired = desiredRemoteVolume
            desiredRemoteVolume = RemoteVolumeDesired()
            if let muted = desired.muted {
                await writeRemoteRendererMute(muted, refresh: desired.percent == nil)
                guard remoteVolumeWriteTask.isCurrent(token) else { return }
            }
            if let percent = desired.percent {
                await writeRemoteRendererVolume(percent)
            }
        }
    }

    private func writeRemoteRendererVolume(_ percent: Int) async {
        guard let url = selectedRemoteRenderingControlURL(), let targetID = session?.lan.selectedRenderer?.id else { return }
        do {
            try await RenderingControl.setVolume(controlURL: url, percent: percent)
            guard !Task.isCancelled, session?.lan.selectedRenderer?.id == targetID else { return }
            await refreshRemoteRendererVolume()
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard !Task.isCancelled, let session, session.lan.selectedRenderer?.id == targetID else { return }
            session.log(.stream, "Renderer volume set failed: \(error.localizedDescription)")
            if await refreshRemoteRendererVolume() == false {
                guard !Task.isCancelled, self.session?.lan.selectedRenderer?.id == targetID else { return }
                remoteRendererVolumeLoaded = false
            }
        }
    }

    private func writeRemoteRendererMute(_ muted: Bool, refresh: Bool = true) async {
        guard let url = selectedRemoteRenderingControlURL(), let targetID = session?.lan.selectedRenderer?.id else { return }
        do {
            try await RenderingControl.setMute(controlURL: url, muted: muted)
            guard refresh, !Task.isCancelled, session?.lan.selectedRenderer?.id == targetID else { return }
            await refreshRemoteRendererVolume()
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard !Task.isCancelled, let session, session.lan.selectedRenderer?.id == targetID else { return }
            session.log(.stream, "Renderer mute set failed: \(error.localizedDescription)")
            if await refreshRemoteRendererVolume() == false {
                guard !Task.isCancelled, self.session?.lan.selectedRenderer?.id == targetID else { return }
                remoteRendererVolumeLoaded = false
            }
        }
    }
}
