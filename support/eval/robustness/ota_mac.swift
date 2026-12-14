// SPDX-License-Identifier: AGPL-3.0-or-later
// Private helper for ota_capture.py. No sound settings are changed system-wide.
import AVFoundation
import CoreAudio
import AudioToolbox
import Foundation

struct Failure: Error, CustomStringConvertible {
    let description: String
    init(_ message: String) { description = message }
}

func property<T>(_ device: AudioObjectID, _ selector: AudioObjectPropertySelector,
                 _ initial: T) throws -> T {
    var address = AudioObjectPropertyAddress(mSelector: selector,
        mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
    var value = initial
    var size = UInt32(MemoryLayout<T>.size)
    let status = withUnsafeMutablePointer(to: &value) {
        AudioObjectGetPropertyData(device, &address, 0, nil, &size, $0)
    }
    guard status == noErr else { throw Failure("Core Audio device lookup failed (\(status))") }
    return value
}

// Select the microphone and speakers independently, even if a headset is default.
func builtIn(_ scope: AudioObjectPropertyScope) throws -> AudioDeviceID {
    let system = AudioObjectID(kAudioObjectSystemObject)
    var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
        mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    guard AudioObjectGetPropertyDataSize(system, &address, 0, nil, &size) == noErr,
          size > 0 else { throw Failure("Cannot enumerate audio devices") }
    var devices = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.stride)
    guard AudioObjectGetPropertyData(system, &address, 0, nil, &size, &devices) == noErr
        else { throw Failure("Cannot read audio devices") }
    address.mSelector = kAudioDevicePropertyStreams
    address.mScope = scope
    for id in devices {
        let transport = try? property(id, kAudioDevicePropertyTransportType, UInt32(0))
        guard transport == kAudioDeviceTransportTypeBuiltIn,
              AudioObjectGetPropertyDataSize(id, &address, 0, nil, &size) == noErr,
              size > 0 else { continue }
        return id
    }
    throw Failure("Missing built-in microphone or speakers")
}

func label(_ id: AudioDeviceID) throws -> String {
    let name = try property(id, kAudioObjectPropertyName, Optional<Unmanaged<CFString>>.none)
    return name?.takeRetainedValue() as String? ?? "device \(id)"
}

// Pin only the local unit. Recheck after engine startup and at the end of the take.
func route(_ node: AVAudioIONode, to id: AudioDeviceID, select: Bool = false) throws {
    guard let unit = node.audioUnit else { throw Failure("No device audio unit") }
    var device = id
    var size = UInt32(MemoryLayout.size(ofValue: id))
    let key = kAudioOutputUnitProperty_CurrentDevice
    if select {
        let status = AudioUnitSetProperty(unit, key, kAudioUnitScope_Global, 0, &device, size)
        guard status == noErr else { throw Failure("Cannot select device \(id), status \(status)") }
    }
    device = 0
    guard AudioUnitGetProperty(unit, key, kAudioUnitScope_Global, 0, &device, &size) == noErr,
          device == id else { throw Failure("Audio route changed") }
}

func capture(_ stimulus: URL, _ destination: URL, gain: Float) throws {
    let mic = try builtIn(kAudioDevicePropertyScopeInput)
    let speaker = try builtIn(kAudioDevicePropertyScopeOutput)
    let source = try AVAudioFile(forReading: stimulus)
    let permission = DispatchSemaphore(value: 0)
    AVCaptureDevice.requestAccess(for: .audio) { _ in permission.signal() }
    guard permission.wait(timeout: .now() + 60) == .success,
          AVCaptureDevice.authorizationStatus(for: .audio) == .authorized else {
        throw Failure("Microphone access required. Check Privacy & Security > Microphone.")
    }

    let engine = AVAudioEngine()
    let recorder = AVAudioEngine()
    let input = recorder.inputNode
    try input.setVoiceProcessingEnabled(false)
    try route(input, to: mic, select: true)
    try route(engine.outputNode, to: speaker, select: true)
    let hardware = input.inputFormat(forBus: 0)
    guard hardware.sampleRate > 0, hardware.channelCount > 0,
          let format = AVAudioFormat(standardFormatWithSampleRate: hardware.sampleRate,
                                     channels: hardware.channelCount),
          !input.isVoiceProcessingEnabled,
          !engine.outputNode.isVoiceProcessingEnabled else {
        throw Failure("Microphone unavailable or voice processing still enabled")
    }

    // Only the player feeds the speakers. The microphone goes to a private CAF file.
    let player = AVAudioPlayerNode()
    engine.attach(player)
    engine.connect(player, to: engine.mainMixerNode, format: source.processingFormat)
    let recording = try AVAudioFile(forWriting: destination, settings: format.settings)
    let failed = DispatchSemaphore(value: 0)
    input.installTap(onBus: 0, bufferSize: 8192, format: format) { buffer, _ in
        do { try recording.write(from: buffer) } catch { failed.signal() }
    }
    defer {
        engine.stop()
        recorder.stop()
        input.removeTap(onBus: 0)
    }
    let finished = DispatchSemaphore(value: 0)
    player.scheduleFile(source, at: nil, completionCallbackType: .dataPlayedBack) { _ in
        finished.signal()
    }
    try recorder.start()
    try engine.start()
    try route(input, to: mic)
    try route(engine.outputNode, to: speaker)
    player.volume = gain
    player.play()
    let duration = Double(source.length) / source.processingFormat.sampleRate
    guard finished.wait(timeout: .now() + duration + 5) == .success else {
        throw Failure("Timed out playing stimulus")
    }
    // Drain the input tap. The stimulus also contains trailing silence.
    Thread.sleep(forTimeInterval: 0.4)
    guard failed.wait(timeout: .now()) == .timedOut, engine.isRunning,
          recorder.isRunning, !input.isVoiceProcessingEnabled, !engine.outputNode.isVoiceProcessingEnabled else {
        throw Failure("Recording failed or audio configuration changed")
    }
    try route(input, to: mic)
    try route(engine.outputNode, to: speaker)
    let metadata: [String: Any] = [
        "recording_device": try label(mic), "playback_device": try label(speaker),
        "player_gain": player.volume, "mic_sample_rate": hardware.sampleRate,
        "voice_processing": input.isVoiceProcessingEnabled,
    ]
    let json = try JSONSerialization.data(withJSONObject: metadata)
    FileHandle.standardOutput.write(json)
}

let args = CommandLine.arguments
guard args.count == 5, args[1] == "--capture", let gain = Float(args[4]),
      gain > 0, gain <= 0.25 else {
    fputs("Use the Python OTA driver with --capture for a live session.\n", stderr)
    exit(2)
}
do {
    try capture(URL(fileURLWithPath: args[2]), URL(fileURLWithPath: args[3]), gain: gain)
} catch {
    fputs("\(error)\n", stderr)
    exit(1)
}
