import AVFAudio
import Foundation
import Virtualization

// Local to this VM. A separate vsock for each output keeps audio independent
// of HAP uploads, input and shutdown. Never open an input node or save samples.
final class DesktopAudio: NSObject, VZVirtioSocketListenerDelegate {
    private let listener = VZVirtioSocketListener()
    private let streams = DispatchSemaphore(value: 4)
    // Set only by session-test before boot for an output-only mixer check.
    var checkMixer: ((AVAudioMixerNode) -> Void)?

    func listen(on device: VZVirtioSocketDevice) {
        listener.delegate = self
        device.setSocketListener(listener, forPort: 5051)
    }

    func listener(_ listener: VZVirtioSocketListener, shouldAcceptNewConnection connection: VZVirtioSocketConnection,
                  from socketDevice: VZVirtioSocketDevice) -> Bool {
        guard streams.wait(timeout: .now()) == .success else { return false }
        let stream = Playback(connection)
        DispatchQueue.global(qos: .userInitiated).async { [streams, checkMixer] in
            defer { streams.signal() }
            stream.play(checkMixer: checkMixer)
        }
        return true
    }
}

private final class Playback: @unchecked Sendable {
    // Keep the connection alive through the last render callback. Only the
    // worker reads and only the acknowledgement queue writes.
    private let connection: VZVirtioSocketConnection
    private let replies = DispatchQueue(label: "hr.audio.ack")
    private let slots = DispatchSemaphore(value: 3)
    private var fd: Int32 { connection.fileDescriptor }

    init(_ connection: VZVirtioSocketConnection) { self.connection = connection }

    private func receive(_ dest: UnsafeMutableRawPointer, _ length: Int) -> Bool {
        var done = 0
        while done < length {
            var item = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
            let ready = poll(&item, 1, 5000)
            if ready < 0 && errno == EINTR { continue }
            guard ready > 0 else { return false }
            let n = Darwin.read(fd, dest.advanced(by: done), length - done)
            if n < 0 && (errno == EINTR || errno == EAGAIN) { continue }
            guard n > 0 else { return false }
            done += n
        }
        return true
    }

    private func word() -> UInt32? {
        var value: UInt32 = 0
        return receive(&value, 4) ? UInt32(littleEndian: value) : nil
    }

    func play(checkMixer: ((AVAudioMixerNode) -> Void)?) {
        guard word() == 0x31415248, let rate = word(), (8000...192000).contains(rate),
              let format = AVAudioFormat(standardFormatWithSampleRate: Double(rate), channels: 2) else { return }
        var on: Int32 = 1
        guard setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, 4) == 0 else { return }

        let engine = AVAudioEngine()
        let player = AVAudioPlayerNode()
        engine.attach(player)
        guard engine.outputNode.outputFormat(forBus: 0).sampleRate > 0 else { return }
        engine.connect(player, to: engine.mainMixerNode, format: format)
        checkMixer?(engine.mainMixerNode)
        do { try engine.start() }
        catch { print("AUDIO engine start failed", error.localizedDescription); return }
        defer {
            player.stop()
            if checkMixer != nil { engine.mainMixerNode.removeTap(onBus: 0) }
            engine.stop()
        }
        var samples = [Int16](repeating: 0, count: Int(rate/50)*2)
        var started = false
        while let frames = word(), frames > 0, frames <= rate/50 {
            guard slots.wait(timeout: .now() + 1) == .success,
                  samples.withUnsafeMutableBytes({ receive($0.baseAddress!, Int(frames)*4) }),
                  let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames),
                  let out = buffer.floatChannelData else { return }
            buffer.frameLength = frames
            for i in 0..<Int(frames) {
                out[0][i] = Float(samples[i*2]) / 32768
                out[1][i] = Float(samples[i*2+1]) / 32768
            }
            player.scheduleBuffer(buffer, completionCallbackType: .dataRendered) { [self] type in
                // Keep all socket operations off the audio thread.
                replies.async { [self] in
                    slots.signal()
                    var ack: UInt8 = 65
                    if type != .dataRendered || Darwin.send(fd, &ack, 1, MSG_DONTWAIT) != 1 {
                        Darwin.shutdown(fd, SHUT_RDWR)
                    }
                }
            }
            if !started { player.play(); started = true }
        }
    }
}
