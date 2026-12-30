import Foundation
import AVFAudio
import Virtualization

// Inspect just this VM's mixer, never the microphone or system output. Keep
// counts, not audio. Boot sounds alone must not pass the pause/resume test.
private final class ToneCheck {
    private let lock=NSLock()
    private var success=false
    var passed:Bool {lock.withLock {success}}
    func attach(_ mixer:AVAudioMixerNode) {
        let rate=mixer.outputFormat(forBus:0).sampleRate
        let window=Int(rate/40) // 25 ms contains 12 cycles at 480 Hz
        guard window>0 else {return}
        var frames=0, crosses=0, quiet=0, pulse=0
        var low=false, peaked=false, first=false, gap=false
        mixer.installTap(onBus:0,bufferSize:1024,format:nil){[self] buffer,_ in
            guard let samples=buffer.floatChannelData?[0] else {return}
            for i in 0..<Int(buffer.frameLength){
                let s=samples[i]
                if s < -0.00003 {low=true;peaked=true}
                if s > 0.00003 && low {crosses+=1;low=false}
                frames+=1
                if frames != window {continue}
                if (11...13).contains(crosses) {
                    pulse+=1
                    if pulse==5 {
                        if first && gap {lock.withLock {success=true}}
                        first=true;gap=false
                    }
                }else {pulse=0}
                quiet=peaked ? 0:quiet+1
                if first && quiet>=6 {gap=true}
                frames=0;crosses=0;peaked=false
            }
        }
    }
}

// Check the real desktop shutdown path on a private clone. A filesystem marker
// proves disk continuity only; HAP-level data still needs its own round trip.
@main struct DesktopSession {
    static var testHAP: URL? {
        let args=CommandLine.arguments
        return args.count==3 && (args[1]=="--package" || args[1]=="--live-package") ? URL(fileURLWithPath:args[2]):nil
    }
    /// The package goes over while the desktop runs, not before it starts.
    static var live: Bool {CommandLine.arguments.count==3 && CommandLine.arguments[1]=="--live-package"}
    static var audioTest:Bool {CommandLine.arguments.dropFirst().elementsEqual(["--audio"])}
    static var offline:Bool {CommandLine.arguments.dropFirst().elementsEqual(["--offline"])}
    // Boot the shipping image with sound enabled, without a diagnostic tone.
    static var playback:Bool {CommandLine.arguments.dropFirst().elementsEqual(["--playback"])}
    static var gpu:DesktopGraphics {
        if CommandLine.arguments.dropFirst().elementsEqual(["--metalfx"]) {return .metalFX}
        if CommandLine.arguments.dropFirst().elementsEqual(["--metal"]) {return .metal}
        return .software
    }
    @MainActor static func run(_ lab: Lab, _ marker:String, _ first:Bool) async throws {
        let log=lab.data.appendingPathComponent(first ? "desktop.log":"offline.log")
        let withSound=audioTest || playback
        let online=first && testHAP==nil && !withSound && !offline && gpu == .software
        let m=try Machine(lab:lab,log:log,rootName:"runtime.img",desktop:true,networkEnabled:online,reduceEffects:true,
                          audio:withSound,audioTest:audioTest && first,graphicsMode:gpu,checkGPU:gpu != .software)
        let meter=ToneCheck()
        if audioTest && first {m.output?.checkMixer=meter.attach}
        do {
            try await m.boot()
            guard try await m.request("HELLO").hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError("handshake")}
            if first {
                if let hap=testHAP {if !live {try await m.stagePackage(hap)}} else {
                    // Non-executable transfer fixture. bm must reject the malformed package.
                    let fixture=lab.data.appendingPathComponent("invalid.hap")
                    var payload=Data([0x50,0x4b,3,4])
                    payload.append(Data(repeating:0,count:256*1024))
                    try payload.write(to:fixture)
                    defer {try? FileManager.default.removeItem(at:fixture)}
                    try await m.stagePackage(fixture)
                }
                guard try await m.request("SAVE "+marker)=="SAVED" else {throw TestError("marker failed")}
            } else {
                guard try await m.request("READ")=="VALUE "+marker else {throw TestError("marker missing on cold boot")}
                print("PASS marker read on cold boot")
            }
            let watcher=Task { @MainActor in
                var handed=false, flipped=false
                for _ in 0..<90 {
                    if Task.isCancelled{return}
                    if let data=try? Data(contentsOf:log){
                        let body=String(decoding:data,as:UTF8.self)
                        if first, !flipped, body.contains("SESSION boot complete") {
                            flipped=true
                            _=m.setMacScroll(true); try? await Task.sleep(for:.milliseconds(300)); _=m.setMacScroll(false)
                        }
                        if first, live, !handed, let hap=testHAP, body.contains("SESSION boot complete") {
                            handed=true
                            print("Handing the package to the running desktop")
                            do {try await m.installPackage(hap)} catch {print("send failed:",error)}
                        }
                        if body.contains("SESSION boot complete") && body.contains("BOOT 25s ") &&
                           (!first || !audioTest || body.contains("AUDIOPROBE exit=") || body.contains("BOOT 35s ")) &&
                           (!first || body.contains("HAP rejected") || body.contains("HAP installed")) {
                            print("Requesting HarmonyOS poweroff")
                            _=m.endSession(save:true)
                            return
                        }
                    }
                    try? await Task.sleep(for:.seconds(1))
                }
                await m.abort()
            }
            defer {watcher.cancel()}
            let result=try await m.request("SESSION",timeout:125000)
            try await m.shutdown()
            let body=String(decoding:try Data(contentsOf:log),as:UTF8.self)
            let size=ScreenSize.fromEnvironment
            let rate=DisplayRate.fromEnvironment.rawValue
            guard body.contains("PANEL size \(size.text)"),
                  body.contains("virtio-gpu: \(size.width) x \(size.height) "),
                  body.contains("DISPLAY connected \(size.text) at \(rate) Hz") else {
                throw TestError("Desktop size or target refresh rate did not match the request")
            }
            if gpu != .software {
                if let mode=ProcessInfo.processInfo.environment["HR_DRAW_MODE"], ["4","5"].contains(mode) {
                    let lines=body.split(whereSeparator:{$0.isNewline}).filter{$0.contains(" BATCH ")}
                    let reused=lines.contains(where:{$0.contains("BATCH CACHE texture=") && !$0.contains("texture=0 ")})
                    guard lines.contains(where:{$0.contains("BATCH IO packets=") && $0.contains("failed=0 ")}),
                          lines.contains(where:{$0.contains("BATCH check=") && !$0.contains("rgb=0 ") && $0.contains("over2=0 ")}),
                          !body.contains("fallback=original"),
                          !lines.contains(where:{($0.contains("failed=") && !$0.contains("failed=0 ")) ||
                                                ($0.contains("over2=") && !$0.contains("over2=0 "))}),
                          mode=="5" ? reused : lines.contains(where:{$0.contains("BATCH Apple batches=")}) else {
                        throw TestError("Missing batch validation, mismatch or fallback")
                    }
                    for line in lines.suffix(8) {print(line)}
                }
                if let mode=ProcessInfo.processInfo.environment["HR_DRAW_MODE"], ["1","2","3"].contains(mode) {
                    let record=body.split(whereSeparator:{$0.isNewline}).filter{$0.hasPrefix("VKDRAW ")}
                    for entry in record where entry.contains("translated") || entry.contains("fallback") || entry.contains("Apple draw") {
                        print(entry)
                    }
                    guard record.contains(where:{$0.contains("SPIR-V translated")}),
                          record.contains(where:{$0.contains("compare pair=") && !$0.contains("rgb=0 ") && $0.contains("over2=0 ")}),
                          !record.contains(where:{$0.contains("draw unavailable")}),
                          mode=="2" || record.contains(where:{$0.contains("Apple draw")}) else {
                        throw TestError("No verified GPU draw in this session")
                    }
                }
                let lines=body.split(whereSeparator:{$0.isNewline}).filter{$0.hasPrefix("METAL ")}
                for line in lines {print(line)}
                guard let gfx=m.graphics,!body.contains("METAL fallback"),
                    lines.contains(where:{$0.contains("different=0 visible=") && !$0.hasSuffix("visible=0")}),
                    lines.contains(where:{$0.contains("output=\(gfx.output.text)") && !$0.contains("gpuUs=0 ")})
                    else {throw TestError("Metal path or readback missing")}
            }
            if !withSound && body.contains("AUDIO open ") {throw TestError("Unexpected audio output")}
            if withSound {
                for line in body.split(whereSeparator:{$0.isNewline}) where line.hasPrefix("AUDIO") || line.hasPrefix("OHOS AUDIO") {print(line)}
                guard !body.contains("AUDIO render timeout"), !body.contains("AUDIO Mac connection unavailable"),
                      body.contains("AUDIO Mac rendered nonzero PCM") else {throw TestError("No sound rendered on Mac")}
                if first && audioTest {
                    guard body.contains("OHOS AUDIO pause frames="),body.contains("OHOS AUDIO stop frames="),
                          body.contains("AUDIOPROBE exit=0"),meter.passed else {throw TestError("Expected two 480 Hz pulses on the Mac mixer")}
                    print("PASS Mac mixer received two 480 Hz pulses with a silence between them")
                } else if body.contains("AUDIOPROBE") {throw TestError("unexpected test tone")}
            }
            for line in body.split(whereSeparator:{$0.isNewline}) where ["HAP ","VM ","PANEL material","SHUTDOWN ","SESSION ","LINUX network_devices","NETWORK source","VIRTIO scroll","VIRTIO input devices","PANEL size","virtio-gpu","DISPLAY connected","[  "].contains(where:{line.hasPrefix($0)}) {print(line.prefix(120))}
            if first {
                if testHAP != nil {
                    guard body.contains("HAP installed") else {throw TestError("Package not installed. See bm status above.")}
                } else {
                    guard body.contains("HAP staged bytes=262148"),body.contains("HAP installing"),
                          body.contains("HAP rejected status="),!body.contains("HAP installed")
                          else {throw TestError("HAP negative test failed")}
                }
            }else if body.contains("HAP installing") {throw TestError("staging leaked across cold boot")}
            guard result=="RESULT 0",body.contains("SHUTDOWN harmony=1"),body.contains("SHUTDOWN unmounted=1"),
                body.contains(online ? "adapters=1 dhcp=1":"adapters=0 dhcp=0"),
                body.contains(online ? "network_devices=1 eth0=1":"network_devices=0 eth0=0")
                else {throw TestError("desktop poweroff or network state failed")}
        } catch {await m.abort();throw error}
    }
    @MainActor static func main() async {
        signal(SIGPIPE,SIG_IGN)
        setbuf(stdout,nil)
        guard CommandLine.arguments.count==1 || gpu != .software || audioTest || playback || offline || testHAP != nil else {
            print("Usage: session-test [--metal | --metalfx | --offline | --audio | --playback | --package file.hap | --live-package file.hap]")
            exit(2)
        }
        let base=URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/Instances")
        let fm=FileManager.default
        let scratch=URL(fileURLWithPath:"/private/tmp/hr-session-"+UUID().uuidString)
        do {
            let lock=try LabLock(base)
            defer {withExtendedLifetime(lock){}}
            try fm.createDirectory(at:scratch,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
            let src=base.appendingPathComponent("preview-seed-login/probe.img")
            let dest=scratch.appendingPathComponent("probe.img")
            guard clonefile(src.path,dest.path,0)==0,chmod(dest.path,0o600)==0 else {throw TestError("clone failed")}
            let store=DesktopStore(base:scratch.appendingPathComponent("isolated"))
            defer {
                try? fm.removeItem(at:dest)
                try? fm.removeItem(at:store.base)
            }
            let info=store.base.appendingPathComponent("matebook")
            try fm.createDirectory(at:info,withIntermediateDirectories:true)
            try Data("test fixture".utf8).write(to:info.appendingPathComponent("verified.json"))
            print("Testing temporary instance",scratch.path)
            let lab=Lab(build:URL(fileURLWithPath:fm.currentDirectoryPath).appendingPathComponent("build"),data:scratch)
            let marker=UUID().uuidString.lowercased().replacingOccurrences(of:"-",with:"")
            try await run(lab,marker,true)
            try store.publish(dest)
            guard let first=try store.source(),clonefile(first.path,dest.path,0)==0,
                  chmod(dest.path,0o600)==0 else {throw TestError("No saved snapshot")}
            try await run(lab,marker,false)
            try store.publish(dest)
            try DesktopStore.checkVolume(store.saved)
            try DesktopStore.checkVolume(store.folder.appendingPathComponent("previous.img"))
            try Data("incomplete".utf8).write(to:dest)
            do {try store.publish(dest);throw TestError("incomplete image was accepted")}
            catch let err as TestError where err.errorDescription=="保存盘大小或类型不正确" {}
            _=try store.source()
            print("PASS: published two generations, offline cold restart and rejected invalid image")
        } catch {print("FAIL",error.localizedDescription);exit(1)}
    }
}
