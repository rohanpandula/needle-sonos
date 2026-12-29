import CoreAudio
import Foundation

// Never use display names or a fallback output for routing.
let dac = ProcessInfo.processInfo.environment["NEEDLE_DAC_UID"] ?? ""
let builtIn = ProcessInfo.processInfo.environment["NEEDLE_INTERNAL_UID"] ?? ""
let audio = AudioHardwareSystem.shared

func describe(_ device: AudioHardwareDevice?) throws -> String {
    guard let device else { return "unavailable" }
    return try "\(device.name) [\(device.uid)]"
}

func outputProperty(_ selector: AudioObjectPropertySelector) -> AudioObjectPropertyAddress {
    AudioObjectPropertyAddress(mSelector: selector, mScope: kAudioObjectPropertyScopeOutput,
                               mElement: kAudioObjectPropertyElementMain)
}

func listOutputs() throws {
    for device in try audio.devices {
        guard (try? device.canBeDefaultOutputDevice) == true,
              let transport = try? device.transportType,
              let name = try? device.name, let uid = try? device.uid else { continue }
        switch transport {
        case kAudioDeviceTransportTypeUSB: print("USB\t\(name)\t\(uid)")
        case kAudioDeviceTransportTypeBuiltIn: print("Built-in\t\(name)\t\(uid)")
        default: continue
        }
    }
}

// Run only during setup. A temporarily missing DAC must not break watch mode.
func checkOutputs() throws {
    guard let usb = try audio.device(forUID: dac), try usb.isAlive,
          try usb.canBeDefaultOutputDevice, try usb.transportType == kAudioDeviceTransportTypeUSB else {
        throw AudioError("Choose a connected USB output with its exact UID.")
    }
    guard let speaker = try audio.device(forUID: builtIn), try speaker.isAlive,
          try speaker.canBeDefaultOutputDevice, try speaker.transportType == kAudioDeviceTransportTypeBuiltIn,
          try speaker.isPropertySettable(address: outputProperty(kAudioDevicePropertyVolumeScalar)) else {
        throw AudioError("Choose built-in speakers with an adjustable main volume.")
    }
    _ = try level(speaker)
}

func scalar(_ device: AudioHardwareDevice) throws -> Float {
    let data = try device.propertyData(address: outputProperty(kAudioDevicePropertyVolumeScalar))
    guard data.count == MemoryLayout<Float>.size else { throw AudioError("Unexpected volume format") }
    let value = data.withUnsafeBytes { $0.loadUnaligned(as: Float.self) }
    guard (0...1).contains(value) else { throw AudioError("Invalid speaker volume") }
    return value
}

func muted(_ device: AudioHardwareDevice) throws -> Bool {
    let data = try device.propertyData(address: outputProperty(kAudioDevicePropertyMute))
    guard data.count == MemoryLayout<UInt32>.size else { throw AudioError("Unexpected mute format") }
    return data.withUnsafeBytes { $0.loadUnaligned(as: UInt32.self) != 0 }
}

func level(_ device: AudioHardwareDevice) throws -> Int {
    Int(try (scalar(device) * 100).rounded())
}

func setLevel(_ percent: Float) throws {
    guard let speaker = try audio.defaultOutputDevice, try speaker.uid == builtIn else {
        throw AudioError("Skipped volume change. Built-in speakers are not selected.")
    }
    // Write only this specific device's scalar. Mute is a separate property.
    let target = percent / 100
    let data = withUnsafeBytes(of: target) { Data($0) }
    try speaker.setPropertyData(address: outputProperty(kAudioDevicePropertyVolumeScalar), data: data)
    for _ in 0..<20 {
        let actual = try scalar(speaker)
        if abs(actual - target) < 0.0001 {
            print("Built-in volume", actual * 100)
            return
        }
        Thread.sleep(forTimeInterval: 0.025)
    }
    throw AudioError("Volume unconfirmed. Built-in level is \(try level(speaker))%")
}

func outputLine() -> String {
    guard let device = try? audio.defaultOutputDevice, let uid = try? device.uid else {
        return "Unknown\t-1"
    }
    switch uid {
    case dac: return "Playbar\t-1"
    case builtIn: return "Mac mini\t\((try? level(device)) ?? -1)"
    default: return "Other\t-1"
    }
}

func watch() throws {
    // CoreAudio can send several notifications for a single output change.
    var previous = ""
    func report(heartbeat: Bool) {
        let line = outputLine()
        guard heartbeat || line != previous else { return }
        previous = line
        FileHandle.standardOutput.write(Data("\(line)\n".utf8))
    }
    var address = AudioObjectPropertyAddress(
        mSelector: kAudioHardwarePropertyDefaultOutputDevice,
        mScope: kAudioObjectPropertyScopeGlobal,
        mElement: kAudioObjectPropertyElementMain
    )
    let status = AudioObjectAddPropertyListenerBlock(audio.id, &address, .main) { _, _ in
        report(heartbeat: false)
    }
    guard status == noErr else { throw AudioError("Output listener failed (\(status))") }
    if let speaker = try audio.device(forUID: builtIn) {
        var volume = outputProperty(kAudioDevicePropertyVolumeScalar)
        let result = AudioObjectAddPropertyListenerBlock(speaker.id, &volume, .main) { _, _ in
            report(heartbeat: false)
        }
        guard result == noErr else { throw AudioError("Volume listener failed (\(result))") }
    }
    report(heartbeat: true)
    let timer = DispatchSource.makeTimerSource(queue: .main)
    timer.schedule(deadline: .now() + 10, repeating: 10)
    timer.setEventHandler { report(heartbeat: true) }
    timer.activate()
    withExtendedLifetime(timer) { RunLoop.main.run() }
}

func route(from source: String, to destination: String) throws {
    let current = try audio.defaultOutputDevice
    let uid = try current?.uid
    if uid == destination {
        print("Already using", try describe(current))
        return
    }
    guard uid == source else {
        print("Skipped unrelated output", try describe(current))
        return
    }
    guard let target = try audio.device(forUID: destination),
          try target.isAlive, try target.canBeDefaultOutputDevice else {
        throw AudioError("Output unavailable \(destination)")
    }
    try audio.setDefaultOutputDevice(target)
    for _ in 0..<40 {
        if try audio.defaultOutputDevice?.uid == destination {
            print("Switched to", try describe(target))
            return
        }
        Thread.sleep(forTimeInterval: 0.05)
    }
    throw AudioError("Switch unconfirmed. Current output is \(try describe(audio.defaultOutputDevice))")
}

struct AudioError: Error, CustomStringConvertible {
    let description: String
    init(_ message: String) { description = message }
}

do {
    let args = Array(CommandLine.arguments.dropFirst())
    if args == ["list"] {
        try listOutputs()
        exit(0)
    }
    guard !dac.isEmpty, !builtIn.isEmpty, dac != builtIn else {
        throw AudioError("Configure both output UIDs using install_mac.py")
    }
    switch args {
    case ["check"]:
        try checkOutputs()
    case [], ["status"]:
        print("Output", try describe(audio.defaultOutputDevice))
        print("Alerts", try describe(audio.defaultSoundEffectsDevice))
        print("Internal", try describe(audio.device(forUID: builtIn)))
        print("Playbar", try describe(audio.device(forUID: dac)))
        if let speaker = try audio.device(forUID: builtIn) {
            print("Internal level", try level(speaker), "scalar", try scalar(speaker),
                  "muted", try muted(speaker))
        }
    case ["watch"]:
        try watch()
    case ["internal"]:
        try route(from: dac, to: builtIn)
    case ["playbar"]:
        try route(from: builtIn, to: dac)
    case ["toggle"]:
        if try audio.defaultOutputDevice?.uid == builtIn {
            try route(from: builtIn, to: dac)
        } else {
            try route(from: dac, to: builtIn)
        }
    case _ where args.count == 2 && args[0] == "level":
        guard let percent = Float(args[1]), percent.isFinite, (0...100).contains(percent) else {
            throw AudioError("Expected a percentage from 0 to 100")
        }
        try setLevel(percent)
    default:
        throw AudioError("Usage: speaker [list|check|status|watch|internal|playbar|toggle|level N]")
    }
} catch {
    FileHandle.standardError.write(Data("\(error)\n".utf8))
    exit(1)
}
