import AppKit
import CoreAudio
import Foundation
import Network
import Observation
import UniformTypeIdentifiers

extension StreamSession {
    func seedPreviewLayout(_ layout: PreviewLayout) {
        let music = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        seedPreviewDevicesAndFormat(music: music)
        switch layout {
        case .streaming:
            seedPreviewStreamingState(music: music)
            seedPreviewMetersAndSpectrum()
            log(.info, "Canvas preview — no HAL")
            log(.format, "Grid hunt lock 24-bit 44.1 kHz")
            log(.stream, "Streaming Music Source 24-bit 44.1 kHz via BlackHole 2ch. Local DAC plays DAC.")
            captureModel.formatRaceSummary = "Race #4 · notify +0ms · source +210ms · confirm +840ms\n44100Hz 24-bit · Hi-Res Lossless preview"
        case .idle:
            seedPreviewIdleState()
        }
        refreshSignalPathChrome()
    }

    private func seedPreviewDevicesAndFormat(music: StreamFormat) {
        let loop = HALAudioDevice(
            previewID: 1,
            name: "BlackHole 2ch",
            uid: "preview-blackhole",
            inputChannels: 2,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdTimes2, StreamFormat.dvdTimes2, StreamFormat.cdTimes4, StreamFormat.dvdTimes4]
        )
        let dac = HALAudioDevice(
            previewID: 2,
            name: "DAC",
            uid: "preview-dac",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: StreamFormat.usbPCMRates.filter { $0 <= StreamFormat.dvdTimes8 + 1 }
        )
        let speakers = HALAudioDevice(
            previewID: 3,
            name: "MacBook Pro Speakers",
            uid: "preview-speakers",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate, StreamFormat.dvdRate]
        )
        devices.loopbackDevices = [loop]
        devices.setSelectedLoopbackID(loop.id)
        devices.loopbackDeviceName = loop.name
        devices.captureSources = [.music]
        devices.monitorDevices = [dac, speakers]
        devices.setSelectedMonitorID(dac.id)
        devices.monitorOutputName = dac.displayName
        volume.hardwareVolumeAvailable = true
        volume.hardwareVolumeKind = .usbDAC
        volume.outputVolumeMode = .software
        volume.hardwareExtras = HALDeviceExtras(hasVolume: true, hasMute: true, hasStereoPan: true, clockSourceCount: 1)
        volume.hardwareVolumeRange = -64...0
        volume.hardwareVolumeDecibels = 0
        self.music.lastMusicFormat = music
        dsp.always24BitPipe = false
        dsp.always32BitPipe = false
        inputFormat = music
        format = music
        tapIOFormat = music
        lan.setDLNAFormat(music)
        output.rendererCaps = RendererCapabilities(rates: dac.availableRates, bitDepths: [16, 24], channels: 2)
        output.pipeCeiling = PipeCeiling.publish(
            remote: .unknown,
            dac: output.rendererCaps,
            remoteArmed: false,
            localDACArmed: true,
            remoteName: nil,
            dacName: dac.displayName,
            previousGeneration: output.pipeCeiling.generation
        )
        output.rendererCaps = output.pipeCeiling.caps
        output.rendererCapsLabel = output.rendererCaps.summary
        // Keep DSP off in preview so capability clamping does not spawn an async PipeMode transition.
        dsp.setIsUpsamplingEnabled(false)
        pipeMode = .mixReady
        lan.renderers = [.localDAC, .localRenderer]
        lan.setSelectedRenderer(.localDAC)
        lan.setOutputModeState(.localDAC)
        lan.streamURL = URL(string: "http://127.0.0.1:49200/pcm")
        lan.dmrURI = lan.streamURL?.absoluteString ?? ""
        devices.captureKind = .processTap
    }

    private func seedPreviewStreamingState(music: StreamFormat) {
        self.music.musicRateOrigin = .hunt
        self.music.track = NowPlayingTrack(
            name: "Hi-Res Lossless preview",
            artist: "Apple Music",
            sampleRate: StreamFormat.cdRate,
            bitRate: 2_300,
            kind: "Apple Lossless audio file",
            persistentID: "preview-track",
            isPlaying: true
        )
        self.music.musicTrackTitle = "Apple Music — Hi-Res Lossless preview"
        self.music.setMusicPlaying(true)
        setIsStreaming(true)
        phase = .playing
        captureModel.captureState = .running(music)
        reclockPhase = .ready
        captureModel.isTapAllowed = true
        captureModel.tapDescription = "Source"
        captureModel.tapLooksInteger = false
        captureModel.tapPayloadKind = .int24
        telemetry.tapGridConfirm = TapGridPolicy.confirmWindows
        telemetry.tapGridConfirm16 = 0
        telemetry.tapGridConfirm24 = TapGridPolicy.confirmWindows
        telemetry.tapSlidingGridOn = true
        telemetry.tapNoData = false
        telemetry.tapIoprocBudget = 4
        telemetry.tapCadenceMeasuredHz = StreamFormat.cdRate
        telemetry.tapCadenceExpectedHz = StreamFormat.cdRate
        telemetry.tapSampleDump = """
        24-bit · bit-perfect · window · LSB 00 0.3% (22/8191) · mat 0 · 24 mean 0.0139 · 16 mean 0.2359
        #  fr ch  float32            i24      hex       err      lsb
        0     0 0   0.25000000   2097152  200000   0.00000000  00
        1     0 1  -0.12500000  -1048576  F00000   0.00000000  00
        """
        devices.tapSampleRate = StreamFormat.cdRate
        devices.loopbackSampleRate = StreamFormat.cdRate
        output.rendererReady = true
        output.serverReady = true
        output.rendererConnected = true
        devices.dacExclusive = true
        devices.localDACLive = true
        devices.dacHALClientKind = .float32
        devices.dacPhysicalWidth = .int32
        devices.dacPhysicalSampleRate = StreamFormat.cdRate
        lan.dmrState = .playing
        lan.setDLNAStatus(.playing)
        telemetry.httpClientCount = 0
        telemetry.httpTxRate = 0
        telemetry.httpRxRate = 0
        telemetry.httpTxActive = false
        telemetry.httpRxActive = false
        telemetry.pipelineLatencyMs = 42
        telemetry.bufferSeconds = 0.18
        telemetry.bufferFill = 0.03
        captureModel.status = "Local DAC exclusive. Streaming 24-bit 44.1 kHz."
    }

    private func seedPreviewMetersAndSpectrum() {
        meterStore.publish(
            VUMeterFrame(
                tap: VUMeterLane(l: 0.46, r: 0.41, holdL: 0.72, holdR: 0.58),
                dsp: VUMeterLane(l: 0.44, r: 0.40, holdL: 0.68, holdR: 0.55),
                httpTx: VUMeterLane(l: 0.40, r: 0.37, holdL: 0.61, holdR: 0.52),
                httpRx: VUMeterLane(l: 0.39, r: 0.36, holdL: 0.58, holdR: 0.50),
                dac: VUMeterLane(l: 0.34, r: 0.32, holdL: 0.54, holdR: 0.48),
                fill: 0.03, seconds: 0.18, holding: false
            )
        )
        let binCount = 1_025
        let fftN = 2_048
        let db = SpectrumPaintMath.paintFlatMagnitudeDb(
            magnitude: [Double](repeating: 1, count: binCount),
            sampleRate: StreamFormat.cdRate,
            fftSize: fftN,
            slopeDbPerOctave: SpectrumSlope.pink.dbPerOctave
        )
        spectrumStore.publish(
            SpectrumFrame(
                tap: SpectrumLane(db: db, dbSecondary: db.map { $0 + 6 }, sampleRate: StreamFormat.cdRate, fftSize: fftN),
                dsp: .silent,
                underlay: .silent,
                delta: .silent,
                bypassHold: .silent,
                tone: .silent,
                soloDelta: .silent,
                shaped: .silent,
                shapedPipe: .silent,
                meters: SpectrumMeters(rmsDb: -18.4, truePeakDb: -5.8, lufsIntegrated: -18.0, crestDb: 12.2, clipCount: 0, truePeakClipCount: 0),
                hold: false,
                dspLive: false,
                dspPipeSampleRate: 0,
                abLive: false,
                holdLive: false,
                deltaKind: .off,
                deltaTitle: "",
                combKind: .none,
                lastStage: .off,
                hopSeq: 0,
                sourceOutBits: 24,
                recordingFloorDb: SpectrumRecordingFloor.levelDb(bins: db, gridBits: 24) ?? -.infinity
            )
        )
    }

    private func seedPreviewIdleState() {
        music.musicRateOrigin = .remembered
        music.clearConfirmedMusicBits()
        music.track = nil
        music.setMusicPlaying(false)
        setIsStreaming(false)
        phase = .monitoring
        captureModel.captureState = .idle
        reclockPhase = .matching
        captureModel.isTapAllowed = true
        captureModel.tapDescription = "Waiting for Music"
        captureModel.tapLooksInteger = false
        captureModel.tapPayloadKind = .unknown
        devices.tapSampleRate = 0
        devices.loopbackSampleRate = StreamFormat.cdRate
        output.rendererReady = true
        output.serverReady = true
        output.rendererConnected = true
        devices.dacExclusive = true
        devices.localDACLive = false
        lan.dmrState = .stopped
        lan.setDLNAStatus(.selected)
        telemetry.httpClientCount = 0
        captureModel.status = "Local DAC connected · exclusive. Start opens ingest."
        log(.info, "Canvas preview — idle, no HAL")
    }
}

extension StreamSession {
    @discardableResult
    func paintSourceToSinkSourceChrome(anyWindowVisible: Bool? = nil) -> QuantapSourceToSinkSourceChrome? {
        playbackEngine.paintActiveSourceChrome(anyWindowVisible: anyWindowVisible)
    }

    @discardableResult
    func paintAppleMusicTapSourceChrome(anyWindowVisible: Bool? = nil) -> QuantapSourceToSinkSourceChrome? {
        var chrome = QuantapSourceToSinkSourceChrome()
        if !output.copySourceToSinkSourceChrome(&chrome) {
            telemetry.resetSourceSlidingTelemetry()
            music.clearConfirmedMusicBits()
            return nil
        }
        telemetry.applySourceSlidingTelemetry(chrome)
        if chrome.paintSlidingOnly != 0 { return chrome }
        paintSourceTapAndFormats(chrome: chrome, anyWindowVisible: anyWindowVisible)
        let phase = paintSourceGridAndStore(chrome: chrome)
        let adoptsMultiplier = quantap_dsp_chrome_adopts_multiplier(Int32(chrome.multiplier), chrome.dspLive) != 0
        paintSourceTelemetryAndCaptureState(chrome: chrome, phase: phase, adoptsMultiplier: adoptsMultiplier)
        return chrome
    }

    private func paintSourceTapAndFormats(
        chrome: QuantapSourceToSinkSourceChrome,
        anyWindowVisible: Bool?
    ) {
        if chrome.tapInstalled != 0 {
            setIfChanged(\.captureModel.isTapAllowed, !playbackEngine.capturesFromLoopback)
            setIfChanged(\.captureModel.tapTCCClientMinted, chrome.ioArmed != 0)
            setIfChanged(\.captureModel.tapIOStartArmed, chrome.ioArmed != 0)
            analyser.syncMeterPump(displayLive: true, anyWindowVisible: anyWindowVisible)
            dsp.setIsUpsamplingEnabled(chrome.dspOn != 0)
            setIfChanged(\.captureModel.signalPathDSPLiveAttached, chrome.dspOn != 0 && chrome.dspLive != 0)
            if chrome.playing != 0 {
                setIsStreaming(true)
            }
        }
        if chrome.lockedHz >= StreamFormat.minRate, chrome.bits >= 16 {
            setIfChanged(\.devices.tapSampleRate, chrome.lockedHz)
            let fmt = StreamFormat(sampleRate: chrome.lockedHz, bitDepth: Int(chrome.bits), channels: 2)
            setIfChanged(\.tapIOFormat, fmt)
            if playbackEngine.usesHostPackedPipe {
                let musicFmt = musicSourceDisplayFormat(fmt, confirmBits: chrome.confirmBits)
                setIfChanged(\.inputFormat, musicFmt)
                setIfChanged(\.music.lastMusicFormat, fmt)
            }
        } else if chrome.rate >= StreamFormat.minRate {
            setIfChanged(\.devices.tapSampleRate, chrome.rate)
            let bits = chrome.bits >= 16 ? Int(chrome.bits) : music.lastMusicFormat.bitDepth
            setIfChanged(\.tapIOFormat, StreamFormat(sampleRate: chrome.rate, bitDepth: bits, channels: 2))
        }
        if chrome.rate >= StreamFormat.minRate {
            setIfChanged(\.gridHuntCandidateHz, chrome.rate)
        }
    }

    private func paintSourceGridAndStore(chrome: QuantapSourceToSinkSourceChrome) -> GridSessionPhase {
        let confirm = Int(chrome.confirmWindows)
        setIfChanged(\.telemetry.tapGridConfirm, confirm)
        setIfChanged(\.telemetry.tapGridConfirm16, chrome.payloadKind == 16 ? confirm : 0)
        setIfChanged(\.telemetry.tapGridConfirm24, chrome.payloadKind == 24 ? confirm : 0)
        if chrome.payloadKind == 16 {
            setIfChanged(\.captureModel.tapPayloadKind, .int16)
        } else if chrome.payloadKind == 24 {
            setIfChanged(\.captureModel.tapPayloadKind, .int24)
        } else {
            setIfChanged(\.captureModel.tapPayloadKind, .unknown)
        }
        let phase: GridSessionPhase = switch Int(chrome.gridPhase) {
        case Int(quantapTrackRatePhaseHunting): .hunting
        case Int(quantapTrackRatePhaseHandingOff): .handingOff
        case Int(quantapTrackRatePhasePlaying): .playing
        case Int(quantapTrackRatePhaseHeld): .held
        default: .idle
        }
        if phase != gridHuntState {
            gridHuntState = phase
        }
        setIfChanged(\.gridLockedHz, LocalDACClock.liveRate(chrome.lockedHz, or: 0))
        if chrome.lockedHz >= StreamFormat.minRate {
            if let origin = CaptureChrome.RateOrigin.locked(
                lockedHz: chrome.lockedHz,
                current: sourceRateOrigin
            ), sourceRateOrigin != origin {
                sourceRateOrigin = origin
            }
            if TrackRateRace.shouldWriteStoreRate(
                identity: gridHunt.trackIdentity,
                identityTrusted: gridHuntIdentityTrusted,
                rateHz: chrome.lockedHz,
                historyEnabled: gridHunt.useTrackSampleRateHistory,
                hasMusicFile: TrackRateRace.musicFileSeedHz(track: music.track) != nil,
                confirm16: telemetry.tapGridConfirm16,
                confirm24: telemetry.tapGridConfirm24,
                modified24: chrome.modified24 != 0,
                requirePlaying: false,
                isPlaying: false,
                isNewTrack: false
            ), let identity = gridHunt.trackIdentity {
                TrackRateStore.shared.rememberAsyncIfChanged(identity, rateHz: chrome.lockedHz)
            }
        }
        return phase
    }

    private func paintSourceTelemetryAndCaptureState(
        chrome: QuantapSourceToSinkSourceChrome,
        phase: GridSessionPhase,
        adoptsMultiplier: Bool
    ) {
        if chrome.egressHz >= StreamFormat.minRate {
            setIfChanged(\.devices.dacPhysicalSampleRate, chrome.egressHz)
        }
        if adoptsMultiplier {
            let prev = dsp.upsampleMultiplier
            if dsp.upsampleMultiplierMode.isAuto {
                dsp.setUpsampleMultiplier(Int(chrome.multiplier))
            } else if let factor = dsp.upsampleMultiplierMode.factor,
                      Int(chrome.multiplier) == factor {
                dsp.setUpsampleMultiplier(factor)
            } else if !dsp.upsampleMultiplierMode.isAuto {
                logSourceToSinkSettings(
                    site: "chrome-mult-guard",
                    "modeWire=\(dsp.upsampleMultiplierMode.rawValue) chromeL=\(chrome.multiplier) "
                        + "sessionL=\(dsp.upsampleMultiplier)"
                )
            }
            if (prev > 1) != (dsp.upsampleMultiplier > 1) {
                volume.syncUnitVolumeDACBump()
            }
        }
        setIfChanged(\.telemetry.tapSilent, chrome.silent != 0)
        setIfChanged(\.telemetry.sourceToSinkSilence, chrome.silence)
        setIfChanged(\.telemetry.tapModified24, chrome.modified24 != 0)
        setIfChanged(\.captureModel.tapLooksInteger, chrome.payloadKind == 16 || chrome.payloadKind == 24)
        setIfChanged(\.telemetry.tapFloatPCMUnitDyadic, chrome.payloadKind == 32 && chrome.sawOffUnitDyadic == 0)
        setIfChanged(
            \.captureModel.huntCadenceChrome,
            MixHuntCadenceSnapshot(
                huntActive: phase == .hunting && chrome.huntArmed != 0,
                cadenceReady: phase == .hunting && chrome.cadenceReady != 0,
                gridOffMusicLive: chrome.huntWhy == Int32(quantapGridHuntWhyGridOff)
                    && chrome.musicIO != 0
            )
        )
        if chrome.tapInstalled != 0, chrome.lockedHz >= StreamFormat.minRate, chrome.bits >= 16 {
            let fmt = StreamFormat(sampleRate: chrome.lockedHz, bitDepth: Int(chrome.bits), channels: 2)
            setIfChanged(\.captureModel.captureState, .running(fmt))
        } else if chrome.tapInstalled == 0 {
            setIfChanged(\.captureModel.captureState, .idle)
        }
    }
}
