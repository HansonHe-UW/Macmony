import Foundation
import Virtualization
import Metal

struct TestError: LocalizedError {
    var errorDescription: String?
    init(_ info: String) { errorDescription = info }
}

struct Lab {
    let build: URL
    let data: URL
    var kernel: URL {
        URL(fileURLWithPath: ProcessInfo.processInfo.environment["HR_KERNEL"] ??
            "/Applications/Docker.app/Contents/Resources/linuxkit/kernel")
    }

    func prepare() throws {
        try FileManager.default.createDirectory(at: data, withIntermediateDirectories: true)
        let disk = data.appendingPathComponent("probe.img")
        if !FileManager.default.fileExists(atPath: disk.path) {
            try FileManager.default.copyItem(at: build.appendingPathComponent("seed.img"), to: disk)
        }
    }
}
final class LabLock {
    let fd: Int32
    init(_ folder: URL) throws {
        let f = open(folder.appendingPathComponent("lab.lock").path, O_RDWR | O_CREAT | O_CLOEXEC, 0o600)
        guard f >= 0 else { throw TestError("无法创建锁文件") }
        guard flock(f, LOCK_EX | LOCK_NB) == 0 else {
            close(f)
            throw TestError("该测试盘正在使用")
        }
        fd = f
    }
    deinit { close(fd) }
}

enum DesktopProfile:Int,CaseIterable {
    case standard = 4, expanded = 6, high = 8
    var memoryGiB:Int {rawValue+2}
    var label:String {"\(rawValue) 核 · \(memoryGiB) GiB"}
    var available:Bool {
        let host=ProcessInfo.processInfo
        return rawValue<=VZVirtualMachineConfiguration.maximumAllowedCPUCount &&
            host.activeProcessorCount>=rawValue+2 &&
            host.physicalMemory>=UInt64(memoryGiB*2)<<30
    }
    static var preferred:Self {
        if let config=ProcessInfo.processInfo.environment["HR_DESKTOP_CORES"],
           let cores=Int(config),let selected=Self(rawValue:cores),selected.available {return selected}
        return expanded.available ? .expanded : .standard
    }
}

/// The desktop's size in pixels. The guest accepts even numbers from 800 x 600 to 3840 x 2400.
struct ScreenSize: Hashable {
    let width: Int, height: Int
    static let standard = ScreenSize(width: 1280, height: 720)
    var label: String {"\(width) × \(height)"}
    var text: String {"\(width)x\(height)"}
    init(width: Int, height: Int) {self.width = width; self.height = height}
    init?(_ text: String?) {
        guard let parts = text?.split(separator: "x",omittingEmptySubsequences:false), parts.count == 2,
              let w = Int(parts[0]), let h = Int(parts[1]),
              (800...3840).contains(w), (600...2400).contains(h), w % 2 == 0, h % 2 == 0 else {return nil}
        width = w; height = h
    }
    /// For the command-line test tools: HR_SIZE=1920x1080.
    static var fromEnvironment: ScreenSize {ScreenSize(ProcessInfo.processInfo.environment["HR_SIZE"]) ?? .standard}
}
enum DrawPolicy:Int,CaseIterable {
    case automatic=3, batched=4, eligible=1, off=0
    static var saved:DrawPolicy {
        let defaults=UserDefaults.standard
        if let value=defaults.object(forKey:"drawPolicy") as? Int,
           let policy=DrawPolicy(rawValue:value) {return policy}
        // Preserve the user's explicit opt-out from the 0.7.2 experiment.
        return defaults.object(forKey:"translateDraws") as? Bool == false ? .off:.automatic
    }
}
enum DisplayRate:Int,CaseIterable {
    case hz30=30, hz60=60, hz90=90, hz120=120
    static var fromEnvironment:DisplayRate {
        Int(ProcessInfo.processInfo.environment["HR_HZ"] ?? "").flatMap(DisplayRate.init(rawValue:)) ?? .hz30
    }
}
@MainActor final class Machine: NSObject, VZVirtualMachineDelegate {
    let vm: VZVirtualMachine
    let serial: FileHandle
    let output:DesktopAudio?
    let graphics:MetalDesktop?
    let effects:VulkanEffects?
    private var trial:FrameTrial?
#if HR_DRAW
    private var drawService:VulkanDraws?
#endif
    var link: VZVirtioSocketConnection?
    var fault: String?
    init(lab: Lab, log: URL, rootName:String="root.img", input:URL?=nil, desktop:Bool=false,profile:DesktopProfile = .preferred,
         networkEnabled:Bool = true,reduceEffects:Bool = ProcessInfo.processInfo.environment["HR_REDUCE_EFFECTS"] == "1",
         macScroll:Bool = false, size:ScreenSize = .fromEnvironment,
         retina:Bool = ProcessInfo.processInfo.environment["HR_SCALE"] == "2",
         audio:Bool = false, audioTest:Bool = false, rate:DisplayRate = .fromEnvironment,
         graphicsMode:DesktopGraphics = .software, checkGPU:Bool = false, paceTest:Bool = false, drawPolicy:DrawPolicy = .off,
         gpuEffects:Bool = ProcessInfo.processInfo.environment["HR_VK_EFFECTS"]=="1") throws {
        let cfg = VZVirtualMachineConfiguration()
        guard VZVirtualMachine.isSupported else { throw TestError("此环境不支持 Apple 虚拟化") }
        let boot = VZLinuxBootLoader(kernelURL: lab.kernel)
        boot.commandLine = "console=hvc0 root=/dev/vda ro rootfstype=ext4 rootwait init=/init panic=-1 loglevel=5"
        // Only BOOT and the interactive SESSION receive a NAT adapter.
        // Never combine access to the firmware share with network access.
        if desktop {
            guard rootName=="runtime.img", input==nil else {throw TestError("联网仅限无共享目录的桌面会话")}
            if networkEnabled {
                let nic=VZVirtioNetworkDeviceConfiguration()
                nic.attachment=VZNATNetworkDeviceAttachment()
                cfg.networkDevices=[nic]
                boot.commandLine+=" ip=dhcp"
            } else {cfg.networkDevices=[]}
            if reduceEffects {boot.commandLine+=" hr.material=2"}
            if paceTest && checkGPU && !networkEnabled {boot.commandLine+=" hr.pace=1"}
            if audio {boot.commandLine+=" hr.audio=1"}
            if audioTest && audio && !networkEnabled {boot.commandLine+=" hr.audiotest=1"}
            // Two fingers scroll in HarmonyOS as they do on the Mac (guest/runtime/input.h).
            if macScroll {boot.commandLine+=" hr.scroll=mac"}
            // The desktop's size in pixels (guest/runtime/size.h); the scanout below is given the same.
            if size != .standard {boot.commandLine+=" hr.size=\(size.width)x\(size.height)"}
            if rate != .hz30 {boot.commandLine+=" hr.hz=\(rate.rawValue)"}
            if let v=ProcessInfo.processInfo.environment["HR_DPI"],Int(v) != nil {boot.commandLine+=" hr.dpi=\(v)"}
            // 304 is what the real MateBook Pro ships with. At 320 the lock screen's date came out cut off and small
            // icons were covered by dark squares; at 304 and 240 neither happened.
            else if retina {boot.commandLine+=" hr.dpi=304"}
            // Experiments with the firmware's off-screen rendering switch (panel.h).
            if let v=ProcessInfo.processInfo.environment["HR_OFFPPI"],Int(v) != nil {boot.commandLine+=" hr.offppi=\(v)"}
            if ProcessInfo.processInfo.environment["HR_OFFSCREEN"]=="0" {boot.commandLine+=" hr.offscreen=0"}
            if let v=ProcessInfo.processInfo.environment["HR_HOLD"],Int(v) != nil {boot.commandLine+=" hr.hold=\(v)"}
            // Where a session spends its time: thread CPU samples and per-frame lines in the serial log (guest/runtime/prof.h).
            if ProcessInfo.processInfo.environment["HR_PROF"]=="1" {boot.commandLine+=" hr.prof=1"}
            // What the renderer asks of Vulkan: calls, shaders, pipeline states (bridge/vk_usage.hpp). 2 also keeps the shaders' code.
            if let v=ProcessInfo.processInfo.environment["HR_VK_USAGE"],v=="1" || v=="2" {boot.commandLine+=" hr.vkusage=\(v)"}
            // Keep whole render passes on the instance's disk to draw again on the Mac (bridge/pass_capture.hpp, tests/PassReplay.cpp).
            if ProcessInfo.processInfo.environment["HR_PASS_CAPTURE"]=="1" {boot.commandLine+=" hr.capture=1"}
            // Comparison only: compile every shader afresh, as before the compiled-shader cache (guest/runtime/desktop.h).
            if ProcessInfo.processInfo.environment["HR_SHADER_CACHE"]=="0" {boot.commandLine+=" hr.shadercache=0"}
            if ProcessInfo.processInfo.environment["HR_SHADER_CACHE"]=="clear" {boot.commandLine+=" hr.shadercache=clear"}
            // The scripted use of the desktop (guest/runtime/work.h): never with a network, only from the test tool.
            if ProcessInfo.processInfo.environment["HR_WORK"]=="1" && !networkEnabled {boot.commandLine+=" hr.work=1"}
            // HarmonyOS follows the Mac's time zone (guest/runtime/desktop.h). Only a plain zone name goes on the command line.
            let zone=TimeZone.current.identifier
            if zone.count<64, zone.unicodeScalars.allSatisfy({$0.isASCII && (CharacterSet.alphanumerics.contains($0) || "/_+-".unicodeScalars.contains($0))}) {
                boot.commandLine+=" hr.zone=\(zone)"
            }
        } else {
            cfg.networkDevices=[]
        }
        if #available(macOS 27,*), desktop,graphicsMode != .software,let device=MTLCreateSystemDefaultDevice() {
            let capture=checkGPU && ProcessInfo.processInfo.environment["MTL_CAPTURE_ENABLED"]=="1"
            let url=capture ? lab.data.appendingPathComponent("boot.gputrace"):nil
            let stats=checkGPU ? nil:log.deletingPathExtension().appendingPathExtension("cadence.txt")
            graphics=try MetalDesktop(device:device,size:size,mode:graphicsMode,diagnostic:checkGPU,trace:url,timing:stats)
#if HR_DRAW
            let drawMode=ProcessInfo.processInfo.environment["HR_DRAW_MODE"] ?? String(drawPolicy.rawValue)
            if ["1","2","3","4","5"].contains(drawMode), let service=try? VulkanDraws(device,
                capture:capture ? lab.data.appendingPathComponent("draw.gputrace"):nil) {
                drawService=service
                boot.commandLine+=" hr.draw=\(drawMode)"
            }
#endif
            if gpuEffects,let gpuFilter=try? VulkanEffects(device) {
                effects=gpuFilter
                boot.commandLine+=" hr.effects=1"
            } else {effects=nil}
            let wanted=Int(ProcessInfo.processInfo.environment["HR_WORKERS"] ?? "") ?? 4
            // Four unless HR_WORKERS asks otherwise; the guest takes one digit, 1 to 6 (guest/runtime/desktop.h).
            boot.commandLine+=" hr.workers=\(max(1,min(wanted,6,profile.rawValue-1)))"
            graphics?.configure(cfg)
            // A measurement, never a default: the guest sends rectangles and the Mac draws them (FrameTrial.swift).
            if ProcessInfo.processInfo.environment["HR_FRAME_TRIAL"]=="1",let graphics,
               let service=try? FrameTrial(device,desktop:graphics) {
                trial=service
                boot.commandLine+=" hr.trial=1"
            }
            boot.commandLine+=" hr.metal=1"
        }else {graphics=nil;effects=nil}
        cfg.bootLoader = boot
        // Keep the ELF/driver probe small. It has no need for the desktop budget.
        let probeOnly = rootName == "runtime.img" && !desktop
        if desktop && !profile.available {throw TestError("请降低启动配置，给 macOS 留出可用内存和处理器")}
        cfg.cpuCount = desktop ? profile.rawValue : (probeOnly ? 2 : 4)
        cfg.memorySize = UInt64(desktop ? profile.memoryGiB*1024 : (probeOnly ? 1536 : 6144)) * 1024 * 1024
        cfg.entropyDevices = [VZVirtioEntropyDeviceConfiguration()]
        cfg.socketDevices = [VZVirtioSocketDeviceConfiguration()]
        let disk = try VZDiskImageStorageDeviceAttachment(url: lab.data.appendingPathComponent("probe.img"), readOnly: false)
        let system = try VZDiskImageStorageDeviceAttachment(url: lab.build.appendingPathComponent(rootName), readOnly: true)
        cfg.storageDevices = [VZVirtioBlockDeviceConfiguration(attachment: system),
                              VZVirtioBlockDeviceConfiguration(attachment: disk)]
        if let input {
            let share = VZVirtioFileSystemDeviceConfiguration(tag:"firmware")
            share.share = VZSingleDirectoryShare(directory:VZSharedDirectory(url:input,readOnly:true))
            cfg.directorySharingDevices = [share]
        }
        let gpu = VZVirtioGraphicsDeviceConfiguration()
        let shown = desktop ? size : .standard
        gpu.scanouts = [VZVirtioGraphicsScanoutConfiguration(widthInPixels: shown.width, heightInPixels: shown.height)]
        cfg.graphicsDevices = [gpu]
        cfg.keyboards = [VZUSBKeyboardConfiguration()]
        cfg.pointingDevices = [VZUSBScreenCoordinatePointingDeviceConfiguration()]
        let configuration = "VM vcpus=\(cfg.cpuCount) memoryMiB=\(cfg.memorySize >> 20) adapters=\(cfg.networkDevices.count) dhcp=\(desktop && networkEnabled ? 1:0)\n"
        try Data(configuration.utf8).write(to: log)
        try FileManager.default.setAttributes([.posixPermissions:0o600],ofItemAtPath:log.path)
        serial = try FileHandle(forWritingTo: log)
        try serial.seekToEnd()
        let tty = VZVirtioConsoleDeviceSerialPortConfiguration()
        tty.attachment = VZFileHandleSerialPortAttachment(fileHandleForReading: nil, fileHandleForWriting: serial)
        cfg.serialPorts = [tty]
        try cfg.validate()
        output=desktop && audio ? DesktopAudio() : nil
        vm = VZVirtualMachine(configuration: cfg)
        super.init()
        vm.delegate = self
    }
    nonisolated func virtualMachine(_ virtualMachine: VZVirtualMachine, didStopWithError error: Error) {
        Task { @MainActor in self.fault = error.localizedDescription }
    }
    func boot() async throws {
        try await vm.start()
        guard let socket = vm.socketDevices.first as? VZVirtioSocketDevice else { throw TestError("vsock unavailable") }
        output?.listen(on:socket)
        if let effects {socket.setSocketListener(effects.listener,forPort:5053)}
        if let trial {socket.setSocketListener(trial.listener,forPort:FrameTrial.port)}
#if HR_DRAW
        if let drawService {socket.setSocketListener(drawService.listener,forPort:5054)}
#endif
        if #available(macOS 27,*) {await graphics?.start(socket)}
        for _ in 0..<150 {
            guard vm.state == .running else { throw TestError(fault ?? "Linux 启动中断，检查串口日志") }
            if let connection = try? await socket.connect(toPort: 5050) {
                link = connection
                return
            }
            try await Task.sleep(for: .milliseconds(100))
        }
        throw TestError("等待客体握手超时，请查看串口日志")
    }
    // One local file before SESSION. No host filesystem is attached.
    /// A local .hap, opened and checked: its descriptor (the caller closes it) and its size.
    private func openPackage(_ url:URL) throws -> (Int32,Int) {
        guard url.isFileURL,url.pathExtension.lowercased()=="hap" else {throw TestError("请选择本地 HAP 文件")}
        let handle=open(url.path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK)
        guard handle>=0 else {throw TestError("无法打开 HAP 文件")}
        var st=stat()
        var header=[UInt8](repeating:0,count:4)
        guard fstat(handle,&st)==0,(st.st_mode & S_IFMT)==S_IFREG,
              (4...536870912).contains(st.st_size),
              header.withUnsafeMutableBytes({pread(handle,$0.baseAddress!,4,0)})==4, header==[80,75,3,4] else {
            close(handle)
            throw TestError("HAP 格式无效或大于 512 MiB")
        }
        return (handle,Int(st.st_size))
    }
    nonisolated private static func pump(_ handle:Int32,_ fd:Int32,_ count:Int) throws {
        var remaining=count
        var buffer=[UInt8](repeating:0,count:65536)
        while remaining>0 {
            let n=buffer.withUnsafeMutableBytes {read(handle,$0.baseAddress!,min(remaining,$0.count))}
            if n<0 && errno==EINTR {continue}
            guard n>0 else {throw TestError("安装包读取中断")}
            var offset=0
            while offset<n {
                var p=pollfd(fd:fd,events:Int16(POLLOUT),revents:0)
                guard poll(&p,1,10000)>0 else {throw TestError("传输超时")}
                let m=buffer.withUnsafeBytes {write(fd,$0.baseAddress!+offset,n-offset)}
                if m<0 && errno==EINTR {continue}
                guard m>0 else {throw TestError("传输中断")}
                offset+=m
            }
            remaining-=n
        }
    }
    /// Before the desktop starts: the guest answers READY and STAGED.
    func stagePackage(_ url:URL) async throws {
        let (handle,count)=try openPackage(url)
        defer {close(handle)}
        guard try await request("HAP "+String(count),timeout:10000)=="READY",
              let link,link.fileDescriptor>=0 else {throw TestError("客体无法接收安装包")}
        let fd=dup(link.fileDescriptor)
        guard fd>=0 else {throw TestError("无法创建传输连接")}
        try await Task.detached {
            defer {close(fd)}
            try Machine.pump(handle,fd,count)
            for expected in "STAGED\n".utf8 {
                var p=pollfd(fd:fd,events:Int16(POLLIN),revents:0)
                var actual:UInt8=0
                guard poll(&p,1,20000)>0, read(fd,&actual,1)==1,actual==expected else {
                    throw TestError("客体没有确认接收全部数据")
                }
            }
        }.value
    }
    /// While the desktop runs, as upstream installs packages: 'H', the size, a line feed and the bytes, on the
    /// session's own connection. The guest answers nothing there, because the session's result is still awaited
    /// on it: the serial log says how it went (HAP staged, HAP installed, HAP rejected, HAP refused).
    private var sendingPackage=false
    func installPackage(_ url:URL) async throws {
        guard !sendingPackage else {throw TestError("上一个安装包还在传送")}
        let (handle,count)=try openPackage(url)
        defer {close(handle)}
        guard let link,link.fileDescriptor>=0 else {throw TestError("会话未连接")}
        let fd=dup(link.fileDescriptor)
        guard fd>=0 else {throw TestError("无法创建传输连接")}
        sendingPackage=true
        defer {sendingPackage=false}
        try await Task.detached {
            defer {close(fd)}
            let header=Array("H\(count)\n".utf8)
            var sent=0
            while sent<header.count {
                let n=header.withUnsafeBytes {write(fd,$0.baseAddress!+sent,$0.count-sent)}
                if n<0 && errno==EINTR {continue}
                guard n>0 else {throw TestError("传输中断")}
                sent+=n
            }
            try Machine.pump(handle,fd,count)
        }.value
    }
    func request(_ command: String, timeout: Int32 = 3000) async throws -> String {
        guard let link, link.fileDescriptor >= 0 else { throw TestError("连接未打开") }
        let fd = dup(link.fileDescriptor)
        guard fd >= 0 else { throw TestError("dup failed") }
        return try await Task.detached {
            defer { close(fd) }
            var bytes = Array((command + "\n").utf8)
            var written = 0
            while written < bytes.count {
                let n = bytes.withUnsafeBytes { write(fd,$0.baseAddress! + written, $0.count - written) }
                guard n > 0 else { throw TestError("客体命令写入失败") }
                written += n
            }
            bytes.removeAll(keepingCapacity: true)
            let end = ProcessInfo.processInfo.systemUptime + Double(timeout)/1000
            while bytes.count < 1024 {
                let remaining:Int32 = timeout<0 ? -1 : max(0, Int32((end - ProcessInfo.processInfo.systemUptime) * 1000))
                var event = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
                guard poll(&event,1,remaining)>0 else { throw TestError("客体命令超时") }
                var c: UInt8 = 0
                guard read(fd,&c,1)==1 else { throw TestError("客体连接已关闭") }
                if c == 10 { return String(decoding: bytes, as: UTF8.self) }
                bytes.append(c)
            }
            throw TestError("客体应答过长")
        }.value
    }
    // Fixed one-byte controls multiplexed with the long-running session request.
    private func sessionByte(_ byte:UInt8) -> Bool {
        // Never between the bytes of a package.
        guard !sendingPackage, let link, link.fileDescriptor >= 0 else { return false }
        var value=byte
        return write(link.fileDescriptor,&value,1)==1
    }
    func endSession(save:Bool=false) -> Bool {sessionByte(save ? 83:81)}
    func releaseInput() { _ = sessionByte(70) }
    func setMacScroll(_ on:Bool) -> Bool {sessionByte(on ? 87:119)}
    func simulateEthernet(_ connected:Bool) -> Bool {sessionByte(connected ? 49:48)}
    func shutdown() async throws {
        guard try await request("STOP") == "BYE" else { throw TestError("关机请求失败") }
        link?.close(); link = nil
        for _ in 0..<100 {
            if vm.state == .stopped { try serial.synchronize(); return }
            if vm.state == .error { break }
            try await Task.sleep(for: .milliseconds(100))
        }
        throw TestError(fault ?? "等待关机超时")
    }
    func abort() async {
        link?.close(); link = nil
        if vm.canStop { try? await vm.stop() }
    }
}
