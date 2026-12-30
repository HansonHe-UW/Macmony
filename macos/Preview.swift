import AppKit
import UniformTypeIdentifiers
import SwiftUI
import Virtualization

@MainActor final class PreviewBench: ObservableObject {
    @Published var vm:Machine?
    @Published var profile = DesktopProfile.preferred
    @Published var reduceEffects = !CommandLine.arguments.contains("--stock-effects")
    @Published var audioEnabled = UserDefaults.standard.object(forKey:"audioOutput") as? Bool ?? true {
        didSet {UserDefaults.standard.set(audioEnabled,forKey:"audioOutput")}
    }
    @Published var editingDisplay=false
    @Published var graphicsChoice=DesktopGraphics(rawValue:UserDefaults.standard.string(forKey:"desktopGraphics") ?? "") ?? .metalFX {
        didSet {UserDefaults.standard.set(graphicsChoice.rawValue,forKey:"desktopGraphics")}
    }
    @Published private(set) var graphicsFallback=false
    @Published var useGPUEffects=UserDefaults.standard.object(forKey:"gpuEffects") as? Bool ?? true {
        didSet { UserDefaults.standard.set(useGPUEffects,forKey:"gpuEffects") }
    }
    @Published private(set) var effectActive=false
    @Published var drawPolicy=DrawPolicy.saved {
        didSet {UserDefaults.standard.set(drawPolicy.rawValue,forKey:"drawPolicy")}
    }
    @Published private(set) var didTranslateDraw=false
    @Published var showCadence=UserDefaults.standard.bool(forKey:"showCadence") {
        didSet {UserDefaults.standard.set(showCadence,forKey:"showCadence")}
    }
    @Published private(set) var frameTiming:String?
    var graphicsMode:DesktopGraphics {
        if !DesktopGraphics.available {return .software}
        if graphicsChoice == .metalFX && (!canRetina || !DesktopGraphics.canScale) {return .metal}
        return graphicsChoice
    }
    var nativeRetina:Bool {retina && canRetina && graphicsMode != .metalFX}
    var displaySummary:String {
        if graphicsFallback {return pixels.label+" · 软件回退"}
        if graphicsMode == .metalFX {
            return "MetalFX  "+size.label+" → "+ScreenSize(width:size.width*2,height:size.height*2).label
        }
        return (graphicsMode == .metal ? "Metal  ":"软件  ")+pixels.label+(nativeRetina ? " Retina":"")
    }
    @Published var rate=DisplayRate(rawValue:UserDefaults.standard.integer(forKey:"displayHz")) ?? .hz30 {
        didSet {UserDefaults.standard.set(rate.rawValue,forKey:"displayHz")}
    }
    /// The desktop's size for the next start. More pixels cost the software renderer more time for each picture.
    @Published var size = ScreenSize(UserDefaults.standard.string(forKey:"displaySize")) ?? .standard {
        didSet {
            UserDefaults.standard.set(size.text,forKey:"displaySize")
            if !canRetina && retina {retina=false}
        }
    }
    /// The sizes offered: a few common ones, and one with the proportions of this Mac's screen, so that full screen has no bars.
    var sizes:[ScreenSize] {
        var all=[ScreenSize(width:1280,height:720),ScreenSize(width:1440,height:900),ScreenSize(width:1600,height:900),
                 ScreenSize(width:1920,height:1080),ScreenSize(width:1920,height:1200)]
        if let own=screenSize, !all.contains(own) {all.append(own)}
        if !all.contains(size) {all.append(size)}
        return all
    }
    /// This screen in points, as even numbers: on a Retina display one desktop pixel is then two by two of the panel's.
    var screenSize:ScreenSize? {
        guard let screen=NSScreen.main else {return nil}
        // A full screen window stays below the camera housing where there is one, so that strip is not counted.
        let f=screen.frame.size, top=screen.safeAreaInsets.top
        return ScreenSize("\(Int(f.width) & ~1)x\(Int(f.height-top) & ~1)")
    }
    /// Use the firmware's native 304 dpi at twice the selected dimensions.
    @Published var retina = UserDefaults.standard.bool(forKey:"retina") {
        didSet {UserDefaults.standard.set(retina,forKey:"retina")}
    }
    var canRetina:Bool {size.width*2<=3840 && size.height*2<=2400}
    /// What the virtual display is given: `size`, doubled with Retina.
    var pixels:ScreenSize {nativeRetina ? ScreenSize(width:size.width*2,height:size.height*2):size}
    @Published var fullScreen=false
    /// Keys and pointer belong to HarmonyOS until Control-Option is pressed (LabApp.swift, RunnerScreenView).
    @Published var captureInput=false {
        didSet {if oldValue && !captureInput {releaseInput()}}
    }
    private var releaseKeys:Any?
    private func watchReleaseKeys(){
        guard releaseKeys==nil else {return}
        releaseKeys=NSEvent.addLocalMonitorForEvents(matching:.flagsChanged){ [weak self] event in
            if event.modifierFlags.intersection([.control,.option,.command,.shift])==[.control,.option] {
                DispatchQueue.main.async {if self?.captureInput==true {self?.captureInput=false}}
            }
            return event
        }
    }
    func toggleFullScreen(){(NSApp.keyWindow ?? NSApp.mainWindow ?? NSApp.windows.first)?.toggleFullScreen(nil)}
    /// Two fingers on the trackpad move the page as they do on the Mac. Kept between launches; takes effect at once.
    @Published var macScroll = UserDefaults.standard.object(forKey:"macScroll") as? Bool ?? true {
        didSet {
            UserDefaults.standard.set(macScroll,forKey:"macScroll")
            if inSession, !stopping, let vm {_ = vm.setMacScroll(macScroll)}
        }
    }
    @Published var running=false
    @Published var package:URL?
    @Published private(set) var installState=""
    @Published private(set) var installing=false
    @Published var keepChanges=false
    @Published var networkEnabled=true
    @Published private(set) var canSave=false
    @Published private(set) var recovery:URL?
    var hasSave:Bool {DesktopStore(base:folder).exists}
    private var saving=false
    @Published var status="已准备启动"
    @Published var detail="选择启动选项，或导入一个本地 HAP。"
    @Published var logs: URL?
    @Published var content=false
    @Published private(set) var ethernet:Bool?
    @Published private(set) var canTestLink=false
    @Published var seconds=0
    @Published var showPanel=false
    private var stopping=false
    private var inSession=false
    private var watchingPackage=false
    private var packageLines=0, packageBase=0 // what the guest has said about packages so far, and how much of it is about earlier ones
    /// A package can be handed over while the desktop runs, as upstream does it.
    var canInstallNow:Bool {running && inSession && !installing && !stopping}
    private let folder=URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/Instances")
    init(){
        keepChanges = DesktopStore(base:folder).exists && !CommandLine.arguments.contains("--preview")
    }
    private func packageError(_ code:Int)->String {
        let reason:String
        switch code {
        case 9568266: reason="安装权限不足"
        case 9568322: reason="签名来源未受信任"
        case 9568423: reason="签名未包含本机"
        default: reason="HAP 安装未通过"
        }
        return "\(reason)（\(code)）"
    }
    var installed:Bool {
        FileManager.default.fileExists(atPath:folder.appendingPathComponent("matebook/verified.json").path) &&
        FileManager.default.fileExists(atPath:folder.appendingPathComponent("matebook/probe.img").path) &&
        Bundle.main.url(forResource:"runtime",withExtension:"img") != nil
    }
    // A copy taken after the setup guide (preview-seed-login) goes before the unattended one:
    // experiments on the desktop then start at the lock screen. Remove or rename that folder to get the guide back.
    private var cached:URL? {seed("preview-seed-login") ?? seed("preview-seed-v3")}
    var startsAfterSetup:Bool {seed("preview-seed-login") != nil}
    private func seed(_ name:String) -> URL? {
        let cache=folder.appendingPathComponent(name)
        let copy=cache.appendingPathComponent("probe.img")
        guard let original=try? Data(contentsOf:folder.appendingPathComponent("matebook/verified.json")),
              let saved=try? Data(contentsOf:cache.appendingPathComponent("source.json")),
              saved==original,
              let attributes=try? FileManager.default.attributesOfItem(atPath:copy.path),
              (attributes[.type] as? FileAttributeType) == .typeRegular,
              (attributes[.size] as? NSNumber)?.int64Value == 32*1024*1024*1024 else {return nil}
        return copy
    }
    func choosePackage(){
        let panel=NSOpenPanel()
        panel.canChooseDirectories=false
        panel.allowsMultipleSelection=false
        panel.allowedContentTypes=[UTType(filenameExtension:"hap") ?? .data]
        panel.message="选择一个本地 HAP，交给鸿蒙包管理器安装。"
        panel.prompt="选择"
        guard panel.runModal() == .OK, let chosen=panel.url else {return}
        guard canInstallNow, let vm else {if !running {package=chosen};return}
        installing=true;watchingPackage=true;packageBase=packageLines;installState="正在传送 "+chosen.lastPathComponent
        Task {
            do {try await vm.installPackage(chosen);if self.installing {self.installState="等待鸿蒙安装"}}
            catch {self.installState=error.localizedDescription;self.installing=false}
        }
    }
    func launch(driverOnly:Bool) {
        guard !running else {return}
        graphicsFallback=false
        effectActive=false
        didTranslateDraw=false
        watchReleaseKeys()
        let persist=keepChanges && !driverOnly
        let selected=driverOnly ? nil:package
        installState="";installing=false;watchingPackage=false;packageLines=0;packageBase=0
        saving=false;canSave=false;recovery=nil
        ethernet=nil;canTestLink=false
        stopping=false;running=true;content=false;seconds=0;showPanel=false
        status="正在准备独立副本"
        detail=(!driverOnly && startsAfterSetup) ? "从设置向导之后的副本启动，原始安装盘保持不变":"原始安装盘保持不变"
        Task {
            let store=DesktopStore(base:folder)
            let fm=FileManager.default
            let scratch=folder.appendingPathComponent("preview-"+UUID().uuidString)
            var created=false, preserve=false
            defer {
                self.ethernet=nil;self.canTestLink=false
                self.running=false;self.inSession=false;self.vm=nil;self.showPanel=false;self.graphicsFallback=false;self.effectActive=false
                self.didTranslateDraw=false
                self.frameTiming=nil
                if created && !preserve {try? fm.removeItem(at:scratch)}
                if preserve {self.recovery=scratch}
                self.canSave=false;self.saving=false;self.installing=false
            }
            do {
                guard installed else {throw TestError("尚无已校验的电脑实例")}
                let lock=try LabLock(folder)
                defer {withExtendedLifetime(lock){}}
                let pristine=folder.appendingPathComponent("matebook/probe.img")
                let previous=try persist ? store.source():nil
                let original=driverOnly ? pristine : (previous ?? cached ?? pristine)
                let work=scratch.appendingPathComponent("probe.img")
                try fm.createDirectory(at:scratch,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
                created=true
                guard clonefile(original.path,work.path,0)==0 else {throw TestError("无法创建 APFS 副本")}
                guard chmod(work.path,0o600)==0 else {throw TestError("无法准备临时盘")}
                let logging=folder.appendingPathComponent("probes")
                try fm.createDirectory(at:logging,withIntermediateDirectories:true)
                let logfile=logging.appendingPathComponent((driverOnly ? "driver-":"preview-")+UUID().uuidString.prefix(8)+".log")
                self.logs=logfile
                let lab=Lab(build:Bundle.main.resourceURL!,data:scratch)
                let m=try Machine(lab:lab,log:logfile,rootName:"runtime.img",desktop:!driverOnly,profile:profile,
                                  networkEnabled:networkEnabled,reduceEffects:reduceEffects,macScroll:macScroll,
                                  size:pixels,retina:nativeRetina,audio:!driverOnly && audioEnabled,rate:rate,
                                  graphicsMode:driverOnly ? .software:graphicsMode,drawPolicy:drawPolicy,gpuEffects:useGPUEffects)
                vm=m
                try await m.boot()
                guard try await m.request("HELLO").hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {
                    throw TestError("无法确认虚拟机握手")
                }
                if stopping{await m.abort();throw CancellationError()}
                if let selected {
                    installing=true;watchingPackage=true;status="正在传送 HAP"
                    try await m.stagePackage(selected)
                    self.package=nil
                    installState="等待鸿蒙安装"
                }
                status=driverOnly ? "正在验证鸿蒙图形驱动":"正在启动鸿蒙系统服务"
                detail=driverOnly ? "测试鸿蒙 Vulkan 加载器和像素读回":"等待合成器提交画面"
                let start=Date()
                let watcher=Task { @MainActor in
                    while !Task.isCancelled {
                        self.seconds=Int(Date().timeIntervalSince(start))
                        if !driverOnly,!self.stopping,let data=try? Data(contentsOf:logfile){
                            let body=String(decoding:data,as:UTF8.self)
                            if body.contains("METAL fallback") {self.graphicsFallback=true}
                            let timing = self.showCadence && !self.graphicsFallback ? m.graphics?.recentCadence:nil
                            if self.frameTiming != timing {self.frameTiming=timing}
                            if body.contains("Metal Gaussian job="),!body.contains("peer disconnected"), !self.effectActive {
                                self.effectActive=true
                            }
                            if body.contains("peer disconnected") {self.effectActive=false}
                            if !self.didTranslateDraw && (body.contains("Apple draw pair=") || body.contains("BATCH Apple batches=")) {
                                self.didTranslateDraw=true
                            }
                            let said=body.split(whereSeparator:{$0.isNewline}).filter{$0.hasPrefix("HAP ")}
                            self.packageLines=said.count
                            if self.watchingPackage, said.count>self.packageBase, let last=said.last {
                                if last.hasPrefix("HAP installed"){self.installState="鸿蒙已确认安装";self.installing=false}
                                else if last.hasPrefix("HAP rejected"){
                                    self.installState="安装未确认，详见日志"
                                    if last.contains("reason=service") {self.installState="开发者安装服务不可用"}
                                    if let number=last.split(separator:" ").first(where:{$0.hasPrefix("code=")}),
                                       let code=Int(number.dropFirst(5)){
                                        self.installState=self.packageError(code)
                                    }
                                    self.installing=false
                                }
                                else if last.hasPrefix("HAP refused"){self.installState="客体未接收安装包，详见日志";self.installing=false}
                                else if last.hasPrefix("HAP signed by this instance"){self.installState="已用本机密钥重签，正在安装"}
                                else if last.hasPrefix("HAP installing")||last.hasPrefix("HAP as published"){self.installState="正在安装 HAP"}
                            }
                            if let start=body.range(of:"NETWORK run/net verified=2 ",options:.backwards),
                               let row=body[start.upperBound...].split(whereSeparator:{$0.isNewline}).first,
                               let kind=row.split(separator:" ").last {
                                self.ethernet = kind=="1"
                                if kind=="1" {self.canTestLink=true}
                            }
                            if body.contains("DISPLAY connected"){
                                self.status="显示服务已连接"
                                self.detail="等待画面缓冲区"
                            }
                            if body.contains("FRAME "){
                                self.detail="已收到画面，等待可见内容"
                                if let last=body.components(separatedBy:"BUNDLES ").dropFirst().last?.components(separatedBy:"\n").first,
                                   let amount=last.components(separatedBy:"total=").dropFirst().first?.prefix(while:{$0.isNumber}) {
                                    self.status=self.startsAfterSetup ? "正在恢复桌面":"正在初始化系统应用"
                                    self.detail="检测到 "+amount+" 个应用目录 · 等待可见画面"
                                }
                                self.showPanel=true
                            }
                            if body.contains("SESSION boot complete") {
                                self.status="系统服务已启动"
                                self.detail=self.startsAfterSetup ? "等待锁屏画面":"等待首次设置画面"
                                self.canSave=persist
                            }
                            if let update=body.components(separatedBy:"PRESENT ").dropFirst().last,
                               let visible=update.components(separatedBy:" pixels=").dropFirst().first?.prefix(while:{$0.isNumber}),
                               let pixels=Int(visible) {
                                self.content = pixels>0
                                if self.content {
                                    self.status=body.contains("SESSION boot complete") ? (persist ? "本地实例":"临时预览") : "正在启动鸿蒙"
                                    self.detail=persist ? "正常关机后保存":"退出后重置"
                                }
                            }
                        }
                        try? await Task.sleep(for:.milliseconds(450))
                    }
                }
                defer {watcher.cancel()}
                inSession = !driverOnly
                preserve=persist
                let result=try await m.request(driverOnly ? "PROBE":"SESSION",timeout:driverOnly ? 120000 : -1)
                inSession=false
                watcher.cancel()
                try await m.shutdown()
                let body=String(decoding:(try? Data(contentsOf:logfile)) ?? Data(),as:UTF8.self)
                if saving {
                    guard stopping, result=="RESULT 0", body.contains("SHUTDOWN init=43"),
                          body.contains("SHUTDOWN harmony=1"), body.contains("SHUTDOWN unmounted=1") else {
                        throw TestError("未确认完整关机，已保留旧存档和未提交的副本")
                    }
                    try store.publish(work)
                    preserve=false
                    status="已关机并保存"
                    detail="下次选择保留更改即可继续使用这份本地实例"
                    return
                }
                if stopping {
                    if persist && (canSave || body.contains("SESSION boot complete")){
                        status="本次更改未提交";detail="启动期间结束会话，已保留未提交的副本。"
                    } else {
                        preserve=false;status="预览已停止";detail="已丢弃临时副本，原始安装盘未修改"
                    }
                    return
                }
                guard result=="RESULT 0" else {throw TestError("客体未通过本轮验证。可查看串口日志。")}
                if body.contains("SESSION renderer stopped") || body.contains("Child process render_service(pid ") {
                    status="鸿蒙渲染服务已退出"
                    detail="已保留本轮串口日志。启动动画不代表桌面已就绪。"
                } else if body.contains("SceneBoard exits") {
                    status="鸿蒙桌面服务启动失败"
                    detail=body.contains("springMotion") ? "SceneBoard 未能加载动画模块。已丢弃临时盘并保留日志。" : "SceneBoard 多次退出。已丢弃临时盘并保留日志。"
                } else if body.contains("SESSION services stopped") {
                    status="鸿蒙服务已退出"
                    detail="未确认进入桌面。原始安装盘未修改，可查看本轮串口日志。"
                } else if driverOnly {
                    let success=body.components(separatedBy:"PASS 4096 RGBA8 pixels").count-1
                    guard success==2 else {throw TestError("未同时通过两条驱动路径")}
                    status="图形驱动验证通过"
                    detail="直接加载与鸿蒙系统加载器各读回 4,096 个正确像素"
                } else {
                    content=body.contains("VISIBLE FRAME")
                    status=content ? "预览已结束":"收到的画面仍为黑屏"
                    detail="已丢弃本次临时盘，保留诊断日志"
                }
            } catch {
                if let vm {await vm.abort()}
                if preserve {
                    status="本次更改未提交"
                    detail=error.localizedDescription+"。副本保留在实例目录。"
                } else {
                    status=stopping ? "预览已停止":"验证中断"
                    detail=stopping ? "原始安装盘未修改":error.localizedDescription
                }
            }
        }
    }
    func releaseInput(){
        guard inSession,!stopping else {return}
        vm?.releaseInput()
    }
    func toggleLink(){
        guard inSession,canTestLink,!stopping,let vm,let ethernet else {return}
        if !vm.simulateEthernet(!ethernet) {status="网线模拟请求未送达"}
    }
    func stop(){
        guard running && !stopping else {return}
        stopping=true
        saving=canSave && inSession
        status=saving ? "正在关机并保存":"正在结束临时会话"
        guard let vm else {return}
        if inSession && vm.endSession(save:saving) {
            Task {
                try? await Task.sleep(for:.seconds(self.saving ? 36:7))
                if self.vm === vm && self.running && self.stopping {await vm.abort()}
            }
        } else {Task {await vm.abort()}}
    }
}

struct PreviewDashboard:View {
    @ObservedObject var model:PreviewBench
    @State private var hint=false
    private var ratio:CGFloat {CGFloat(model.size.width)/CGFloat(model.size.height)}
    private func screen(_ vm:Machine)->some View {
        GuestScreen(machine:vm,captured:model.captureInput,lostFocus:{model.releaseInput()},
                    clicked:{if model.fullScreen && !model.captureInput {model.captureInput=true}})
            .overlay {
                if let gpu=vm.graphics,!model.graphicsFallback {
                    MetalScreen(renderer:gpu).frame(maxWidth:.infinity,maxHeight:.infinity).allowsHitTesting(false)
                }
            }
            .overlay(alignment:.topTrailing) {
                if model.showCadence,let timing=model.frameTiming {
                    Text(timing).font(.caption.monospacedDigit()).foregroundStyle(.white)
                        .padding(.horizontal,10).padding(.vertical,6)
                        .background(.black.opacity(0.75),in:RoundedRectangle(cornerRadius:7))
                        .padding(12).allowsHitTesting(false)
                }
            }
    }
    var body:some View {
        Group {
            if model.fullScreen && model.showPanel, let vm=model.vm {
                // Full screen: the desktop alone, as large as its proportions allow.
                ZStack {
                    Color.black
                    screen(vm).aspectRatio(ratio,contentMode:.fit)
                    if hint {
                        Text("键鼠已交给鸿蒙  ·  按 ⌃⌥ 释放，再按 ⌃⌘F 退出全屏").font(.title3).padding(.horizontal,18).padding(.vertical,10)
                            .background(.black.opacity(0.6),in:Capsule()).foregroundStyle(.white)
                            .frame(maxHeight:.infinity,alignment:.top).padding(.top,40).allowsHitTesting(false)
                    }
                }.ignoresSafeArea()
            } else {dashboard}
        }
        .onReceive(NotificationCenter.default.publisher(for:NSWindow.didEnterFullScreenNotification)){_ in
            model.fullScreen=true
            if model.showPanel {
                model.captureInput=true;hint=true
                Task {try? await Task.sleep(for:.seconds(4));hint=false}
            }
        }
        .onReceive(NotificationCenter.default.publisher(for:NSWindow.willExitFullScreenNotification)){_ in
            model.fullScreen=false;model.captureInput=false
        }
    }
    // The settings are in the menu bar (LabApp.swift). Here: the desktop, what it is doing, and start and stop.
    private var dashboard:some View {
        VStack(alignment:.leading,spacing:12){
            GeometryReader { area in
            let width=min(area.size.width,area.size.height*ratio)
            ZStack{
                LinearGradient(colors:[Color(red:0.055,green:0.08,blue:0.15),Color(red:0.09,green:0.16,blue:0.24)],startPoint:.topLeading,endPoint:.bottomTrailing)
                if model.showPanel,let vm=model.vm {screen(vm)}
                if !model.showPanel || !model.content {
                    VStack(spacing:14) {
                        if model.running {ProgressView().controlSize(.large).colorScheme(.dark)}
                        else {Image(systemName:"display").font(.system(size:46,weight:.light)).foregroundColor(.mint)}
                        Text(model.installed ? model.status : "未检测到电脑实例").font(.title2.bold())
                        Text(model.installed ? model.detail : "请先完成本地安装").foregroundStyle(.white.opacity(0.76)).multilineTextAlignment(.center)
                    }.foregroundStyle(.white).padding(28)
                }
            }.frame(width:width,height:width/ratio)
             .clipShape(RoundedRectangle(cornerRadius:model.showPanel ? 0:14))
             .frame(maxWidth:.infinity,maxHeight:.infinity)
            }.frame(minWidth:782,minHeight:400)
            HStack {
                if model.running {
                    Text("\(model.status)  ·  \(model.seconds) s").foregroundStyle(.secondary).monospacedDigit()
                    if model.captureInput {Text("键鼠已捕获，按 ⌃⌥ 释放").foregroundStyle(.orange)}
                }else{
                    Text("MateBook Pro  ·  HAD-W24  ·  7.0.0.105 SP10").foregroundStyle(.secondary)
                }
                Spacer()
                if model.running {
                    if !model.installState.isEmpty {
                        Text(model.installState).font(.callout).foregroundStyle(.secondary)
                    }
                    Button("导入 HAP…"){model.choosePackage()}.disabled(!model.canInstallNow)
                        .help("把一个本地 HAP 交给正在运行的鸿蒙安装。系统不认它的签名时，用本实例的密钥重签后再装。")
                    Button(model.canSave ? "关机并保存":"结束会话"){model.stop()}.controlSize(.large).disabled(model.installing && model.canSave)
                }else{
                    Button(model.keepChanges ? (model.hasSave ? "继续使用":"创建并启动"):"临时启动"){model.launch(driverOnly:false)}.buttonStyle(.borderedProminent).controlSize(.large).disabled(!model.installed)
                }
            }
            if !model.running, let file=model.package {
                HStack {
                    Text("启动后安装").foregroundStyle(.secondary)
                    Text(file.lastPathComponent).lineLimit(1).truncationMode(.middle)
                    Spacer()
                    Button("取消选择"){model.package=nil}
                }.font(.callout)
            }
            Divider()
            HStack{
                Text(model.keepChanges ? "本地实例  ·  正常关机后保存，保留上一次存档" : "临时副本  ·  退出后重置，请勿登录个人账号")
                Spacer()
                Text(model.networkEnabled ? "NAT 网络":"未连接网卡")
                Text("·  "+model.displaySummary)
                if model.didTranslateDraw {
                    Text("VK → Metal").help("本次会话中有部分 vkCmdDraw 已由 Apple GPU 绘制并回传")
                } else if model.effectActive {
                    Image(systemName:"gpu").help("已收到 Metal 高斯模糊回执")
                }
                Text("·  目标 \(model.rate.rawValue) Hz").monospacedDigit()
            }.foregroundStyle(.secondary).font(.callout)
        }.padding(18).frame(minWidth:826,minHeight:560)
        .onReceive(NotificationCenter.default.publisher(for:NSWindow.didResignKeyNotification)){_ in
            model.captureInput=false
            model.releaseInput()
        }
    }
}
