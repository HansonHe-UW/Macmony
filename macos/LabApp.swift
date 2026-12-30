import AppKit
import SwiftUI
import Virtualization
import QuartzCore

@MainActor final class Bench: ObservableObject {
    @Published var page=0
    @Published var machine: Machine?
    @Published var state = "准备就绪"
    @Published var description = "验证 Linux、运行时和虚拟显示。无需鸿蒙固件。"
    @Published var step = 0
    @Published var busy = false
    @Published var failed = false
    @Published var log: URL?
    @Published var frames = 0
    @Published var handshake = "尚未启动"
    @Published var disk = "等待读回"
    var lab: Lab {
        Lab(build:Bundle.main.resourceURL!, data:URL.applicationSupportDirectory.appendingPathComponent("HarmonyRunner/LabData"))
    }
    func run(){
        guard !busy else {return}
        busy=true; failed=false; step=0; frames=0
        handshake="正在启动";disk="尚未写入"
        Task {
            defer { machine=nil;busy=false }
            do {
                let setup=lab
                try setup.prepare()
                let lock=try LabLock(setup.data)
                defer {withExtendedLifetime(lock){}}
                let value=UUID().uuidString.replacingOccurrences(of:"-",with:"").lowercased()
                for round in 1...2 {
                    state = round==1 ? "正在启动 Linux" : "正在冷启动"
                    description = round==1 ? "建立 Virtio Socket 连接" : "从同一块虚拟磁盘核对上次写入的数据"
                    let file=setup.data.appendingPathComponent("boot-\(round).log")
                    log=file
                    let m=try Machine(lab:setup,log:file)
                    machine=m
                    let start=Date()
                    try await m.boot()
                    let hello=try await m.request("HELLO")
                    guard hello.hasPrefix("HR1 aarch64 4096 ipc-ok msh=42 ") else {throw TestError(hello)}
                    handshake="\(Int(Date().timeIntervalSince(start)*1000)) ms · 4 KB"
                    step=1
                    if round==1 {
                        guard try await m.request("SAVE "+value)=="SAVED" else {throw TestError("无法写入测试盘")}
                        disk="已写入"
                    } else {
                        guard try await m.request("READ")=="VALUE "+value else {throw TestError("磁盘读回不一致")}
                        step=2; disk="数据一致"
                        state="正在验证图形输出"
                        description="Linux 客体运行 Vulkan 计算着色器，逐帧比对实际像素。"
                        let timer=Task { @MainActor in
                            while !Task.isCancelled {
                                if let s=try? String(contentsOf:file,encoding:.utf8) {
                                    frames=s.components(separatedBy:"frames=").dropFirst().compactMap { Int($0.prefix(while: { $0.isNumber })) }.last ?? 0
                                }
                                try? await Task.sleep(for:.milliseconds(180))
                            }
                        }
                        defer {timer.cancel()}
                        let reply=try await m.request("DISPLAY",timeout:55000)
                        guard reply=="DISPLAY OK 600" else {throw TestError(reply)}
                        frames=600; step=3
                    }
                    try await m.shutdown()
                    machine=nil
                }
                state="验证通过";description="测试机已关机。已核对 600 帧图案、双图层和延迟同步。"
            } catch {
                failed=true;state="验证中断";description=error.localizedDescription
                if let machine { await machine.abort() }
            }
        }
    }
}

final class RunnerScreenView:VZVirtualMachineView {
    var lostFocus:(()->Void)?
    var clicked:(()->Void)?
    /// Captured: keys the Mac would act on itself (Command-Tab, Command-Space, Command-Q ...) go to HarmonyOS, and
    /// the Mac's own pointer is hidden over the desktop, which draws one itself.
    var captured=false {
        didSet {
            guard captured != oldValue else {return}
            capturesSystemKeys=captured
            window?.invalidateCursorRects(for:self)
            if captured {window?.makeFirstResponder(self)}
        }
    }
    private static let noCursor:NSCursor={
        let image=NSImage(size:NSSize(width:16,height:16))
        image.lockFocus();NSColor.clear.set();NSRect(x:0,y:0,width:16,height:16).fill();image.unlockFocus()
        return NSCursor(image:image,hotSpot:.zero)
    }()
    override func resetCursorRects() {
        super.resetCursorRects()
        if captured {addCursorRect(bounds,cursor:Self.noCursor)}
    }
    override func mouseDown(with event:NSEvent) {
        clicked?()
        super.mouseDown(with:event)
    }
    override func setFrameSize(_ newSize:NSSize) {
        let changed=bounds.size != newSize
        super.setFrameSize(newSize)
        if changed {lostFocus?();window?.invalidateCursorRects(for:self)}
    }
    override func resignFirstResponder() -> Bool {
        let resign=super.resignFirstResponder()
        if resign {lostFocus?()}
        return resign
    }
}
// VZVirtualMachineView underneath continues to map keyboard and tablet input.
// The output layer follows the same content rectangle, including full screen.
final class MetalSurface:NSView {
    private let surface=CAMetalLayer()
    private let renderer:MetalDesktop
    private var configured=false
    override func hitTest(_ point:NSPoint)->NSView? {nil}
    init(renderer:MetalDesktop){
        self.renderer=renderer
        super.init(frame:.zero)
        wantsLayer=true
        layer?.addSublayer(surface)
    }
    required init?(coder:NSCoder){nil}
    override func viewDidMoveToWindow(){
        super.viewDidMoveToWindow()
        if window != nil {needsLayout=true}
    }
    override func layout(){
        super.layout()
        guard window != nil,bounds.width>0,bounds.height>0 else {return}
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        surface.frame=bounds
        surface.drawableSize=CGSize(width:renderer.output.width,height:renderer.output.height)
        CATransaction.commit()
        if !configured {
            configured=true
            renderer.attach(surface)
        }
    }
}
struct MetalScreen:NSViewRepresentable {
    let renderer:MetalDesktop
    func sizeThatFits(_ proposal:ProposedViewSize,nsView:MetalSurface,context:Context)->CGSize? {
        proposal.replacingUnspecifiedDimensions()
    }
    func makeNSView(context:Context)->MetalSurface {MetalSurface(renderer:renderer)}
    func updateNSView(_ view:MetalSurface,context:Context){}
}
struct GuestScreen:NSViewRepresentable {
    let machine:Machine
    var captured=false
    var lostFocus:(()->Void)?=nil
    var clicked:(()->Void)?=nil
    func makeNSView(context:Context)->RunnerScreenView {
        let view=RunnerScreenView()
        view.lostFocus=lostFocus;view.clicked=clicked
        view.virtualMachine=machine.vm
        view.automaticallyReconfiguresDisplay=false
        view.captured=captured
        return view
    }
    func updateNSView(_ view:RunnerScreenView,context:Context) {
        view.lostFocus=lostFocus;view.clicked=clicked
        if view.virtualMachine !== machine.vm {view.virtualMachine=machine.vm}
        view.captured=captured
    }
}
struct Dashboard:View {
    @ObservedObject var model:Bench
    var body:some View {
        VStack(alignment:.leading,spacing:16){
            HStack(spacing:11){
                Image(systemName:"square.stack.3d.up.fill").font(.title).foregroundStyle(.indigo)
                Text("HarmonyRunner").font(.system(size:22,weight:.semibold))
                Text("开发验证").font(.caption).foregroundStyle(.secondary).padding(.horizontal,7).padding(.vertical,4).background(.quaternary,in:Capsule())
                Spacer()
                Button("串口日志",systemImage:"doc.text"){
                    if let log=model.log {NSWorkspace.shared.activateFileViewerSelecting([log])}
                }.disabled(model.log==nil)
            }
            ZStack{
                LinearGradient(colors:[Color(red:0.055,green:0.08,blue:0.15),Color(red:0.09,green:0.16,blue:0.24)],startPoint:.topLeading,endPoint:.bottomTrailing)
                if let machine=model.machine, model.step==2 {
                    GuestScreen(machine:machine)
                }else{
                    VStack(spacing:15){
                        if model.busy {ProgressView().controlSize(.large).colorScheme(.dark)}
                        else {Image(systemName:model.failed ? "exclamationmark.triangle" : model.step==3 ? "checkmark.circle" : "display.2")
                            .font(.system(size:52,weight:.light)).foregroundStyle(model.failed ? .orange : .mint)}
                        Text(model.state).font(.system(size:23,weight:.medium))
                        Text(model.description).foregroundStyle(.white.opacity(0.76)).textSelection(.enabled).multilineTextAlignment(.center).padding(.horizontal,26)
                    }.foregroundStyle(.white)
                }
            }.frame(width:782,height:440).clipShape(RoundedRectangle(cornerRadius:14))
            HStack(spacing:16){
                meter("ARM64 握手",model.handshake,1)
                Divider().frame(height:34)
                meter("关机后读回",model.disk,2)
                Divider().frame(height:34)
                meter("像素校验","\(model.frames) / 600",3)
                Spacer()
                Button(model.busy ? "正在验证…" : model.step==3 ? "再次验证" : "运行验证"){
                    model.run()
                }.buttonStyle(.borderedProminent).controlSize(.large).disabled(model.busy).keyboardShortcut(.defaultAction)
            }
            Divider()
            Text("M0 + M1    ·    Linux 测试环境    ·    Lavapipe 软件渲染    ·    未加载 HarmonyOS").font(.callout).foregroundStyle(.secondary)
        }.padding(22).frame(width:826)
    }
    func meter(_ name:String,_ value:String,_ n:Int)->some View{
        HStack(spacing:8){
            Image(systemName:model.step>=n ? "checkmark.circle.fill" : "circle").foregroundStyle(model.step>=n ? Color.green : Color.secondary)
            VStack(alignment:.leading,spacing:3){
                Text(name).font(.caption).foregroundStyle(.secondary)
                Text(value).font(.system(size:14,weight:.medium,design:.monospaced))
            }
        }.frame(minWidth:142,alignment:.leading)
    }
}
final class AppDelegate:NSObject,NSApplicationDelegate{
    @MainActor weak var preview:PreviewBench?
    @MainActor weak var bench:Bench?
    @MainActor func applicationShouldTerminate(_ sender:NSApplication)->NSApplication.TerminateReply {
        guard preview?.running==true || bench?.busy==true else { return .terminateNow }
        Task { @MainActor in
            preview?.stop()
            if let vm=bench?.machine {await vm.abort()}
            for _ in 0..<450 {
                if preview?.running != true && bench?.busy != true {break}
                try? await Task.sleep(for:.milliseconds(100))
            }
            sender.reply(toApplicationShouldTerminate:true)
        }
        return .terminateLater
    }
    @MainActor func applicationShouldTerminateAfterLastWindowClosed(_ sender:NSApplication)->Bool { true }
}
// The settings, in groups. Each group is shown twice with the same wording: behind an icon in the window's title bar,
// as in other virtual machine apps, and in the menu bar.
struct PowerItems:View {
    @ObservedObject var model:Bench
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Button(preview.keepChanges ? (preview.hasSave ? "继续使用本地实例":"创建本地实例并启动"):"临时启动"){
            model.page=1;preview.launch(driverOnly:false)
        }.keyboardShortcut("r",modifiers:.command).disabled(preview.running || !preview.installed || model.busy)
        Button(preview.canSave ? "关机并保存":"结束会话"){preview.stop()}
            .disabled(!preview.running || (preview.installing && preview.canSave))
        Toggle("通过 Mac 播放声音",isOn:$preview.audioEnabled).disabled(preview.running)
    }
}
struct PackageItems:View {
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Button("导入 HAP…"){preview.choosePackage()} // running: installed at once; otherwise after the next start
            .disabled(preview.running && !preview.canInstallNow)
        if !preview.running, preview.package != nil {
            Button("取消导入 "+(preview.package?.lastPathComponent ?? "")){preview.package=nil}
        }
    }
}
struct ProcessorItems:View {
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Picker("处理器和内存",selection:$preview.profile){
            ForEach(DesktopProfile.allCases,id:\.rawValue){ entry in
                Text(entry.label).tag(entry).disabled(!entry.available)
            }
        }.pickerStyle(.inline).disabled(preview.running)
    }
}
struct NetworkItems:View {
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Toggle("NAT 网络",isOn:$preview.networkEnabled).disabled(preview.running)
        Button(preview.ethernet==true ? "模拟拔线":"模拟插线"){preview.toggleLink()}
            .disabled(!(preview.running && preview.canTestLink && preview.networkEnabled))
    }
}
struct DisplayItems:View {
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Picker("分辨率",selection:$preview.size){
            ForEach(preview.sizes,id:\.self){ entry in
                Text(entry==preview.screenSize ? entry.label+"（适配此屏幕）":entry.label).tag(entry)
            }
        }.pickerStyle(.inline).disabled(preview.running)
        Button("自定义分辨率…"){preview.editingDisplay=true}.disabled(preview.running)
        Picker("目标刷新率",selection:$preview.rate){
            ForEach(DisplayRate.allCases,id:\.self){ hz in
                Text("\(hz.rawValue) Hz").tag(hz)
            }
        }.pickerStyle(.menu).disabled(preview.running)
        Button("恢复默认显示设置"){
            preview.size = .standard; preview.retina=false; preview.rate = .hz30; preview.graphicsChoice = .software
        }.disabled(preview.running)
        Divider()
        Picker("桌面合成",selection:Binding(get:{preview.graphicsMode},set:{preview.graphicsChoice=$0})){
            Text("软件合成").tag(DesktopGraphics.software)
            Text("Metal 合成").tag(DesktopGraphics.metal).disabled(!DesktopGraphics.available)
            Text("MetalFX 空间放大（2×）").tag(DesktopGraphics.metalFX)
                .disabled(!DesktopGraphics.canScale || !preview.canRetina)
        }.pickerStyle(.inline).disabled(preview.running)
#if HR_DRAW
        Picker("Vulkan 绘制转译",selection:$preview.drawPolicy){
            Text("自动（跳过小区域）").tag(DrawPolicy.automatic)
            Text("批量转译（实验）").tag(DrawPolicy.batched)
            Text("所有兼容绘制（实验）").tag(DrawPolicy.eligible)
            Text("关闭绘制转译").tag(DrawPolicy.off)
        }.pickerStyle(.menu).disabled(preview.running || preview.graphicsMode == .software)
#endif
        Toggle("Metal 高斯模糊（实验）",isOn:$preview.useGPUEffects)
            .disabled(preview.running || preview.graphicsMode == .software)
        Toggle("原生 Retina（两倍像素）",isOn:Binding(get:{preview.nativeRetina},set:{preview.retina=$0}))
            .disabled(preview.running || !preview.canRetina || preview.graphicsMode == .metalFX)
        Toggle("简化特效",isOn:$preview.reduceEffects).disabled(preview.running)
        Toggle("显示窗口帧间隔",isOn:$preview.showCadence)
            .disabled(preview.graphicsMode == .software || preview.graphicsFallback)
        Divider()
        Button(preview.fullScreen ? "退出全屏":"进入全屏"){preview.toggleFullScreen()}
    }
}
struct CustomResolution: View {
    @ObservedObject var preview:PreviewBench
    @State private var width:String
    @State private var height:String
    init(preview:PreviewBench){
        self.preview=preview
        _width=State(initialValue:String(preview.size.width))
        _height=State(initialValue:String(preview.size.height))
    }
    private var size:ScreenSize? {ScreenSize(width+"x"+height)}
    var body:some View {
        VStack(alignment:.leading,spacing:16){
            Text("自定义分辨率").font(.title2.bold())
            HStack {
                TextField("宽度",text:$width).accessibilityLabel("宽度")
                Text("×")
                TextField("高度",text:$height).accessibilityLabel("高度")
            }.textFieldStyle(.roundedBorder).monospacedDigit()
            Text("宽 800–3840，高 600–2400，均为偶数。下次启动时生效。")
                .foregroundStyle(.secondary)
            if let size {
                let double=preview.graphicsMode == .metalFX || preview.nativeRetina
                if double && (size.width>1920 || size.height>1200) {
                    Text("两倍像素超出上限，将按原尺寸输出。").foregroundStyle(.orange)
                } else {
                    let scale=double ? 2:1
                    Text("输出 \(String(size.width*scale)) × \(String(size.height*scale)) 像素")
                }
            } else {
                Text("请输入范围内的偶数宽度和高度。").foregroundStyle(.red)
            }
            HStack {
                Spacer()
                Button("取消"){preview.editingDisplay=false}.keyboardShortcut(.cancelAction)
                Button("应用"){
                    guard let size,!preview.running else {return}
                    preview.size=size;preview.editingDisplay=false
                }.keyboardShortcut(.defaultAction).disabled(size==nil || preview.running)
            }
        }.padding(24).frame(width:410)
    }
}
struct InputItems:View {
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Toggle("捕获键盘和鼠标（按 ⌃⌥ 释放）",isOn:$preview.captureInput).disabled(!preview.showPanel)
        Toggle("Mac 滚动方向",isOn:$preview.macScroll)
        Divider()
        Button("松开鸿蒙里按住的键"){preview.releaseInput()}.disabled(!preview.running)
    }
}
struct InstanceItems:View {
    @ObservedObject var model:Bench
    @ObservedObject var preview:PreviewBench
    var body:some View {
        Toggle("保留更改（本地实例）",isOn:$preview.keepChanges).disabled(preview.running)
        Divider()
        Button("检查驱动"){model.page=1;preview.launch(driverOnly:true)}.disabled(preview.running || !preview.installed)
        Button("在访达中显示串口日志"){
            if let logs=preview.logs{NSWorkspace.shared.activateFileViewerSelecting([logs])}
        }.disabled(preview.logs==nil)
        if let folder=preview.recovery {
            Button("查看保留副本"){NSWorkspace.shared.activateFileViewerSelecting([folder])}
        }
        Divider()
        Picker("页面",selection:$model.page){
            Text("环境自检").tag(0)
            Text("鸿蒙实例").tag(1)
        }.pickerStyle(.inline).disabled(model.busy||preview.running)
    }
}
struct BarInFullScreen:ViewModifier {
    let hide:Bool // before macOS 15 there is no "while the pointer is at the top": the bar is hidden with the desktop shown
    func body(content:Content)->some View {
        if #available(macOS 15.0,*) {content.windowToolbarFullScreenVisibility(.onHover)}
        else {content.toolbar(hide ? .hidden:.visible,for:.windowToolbar)}
    }
}
/// One icon in the title bar that opens a group of settings.
struct BarMenu<Items:View>:View {
    let title:String, symbol:String
    @ViewBuilder var items:()->Items
    var body:some View {
        Menu {items()} label:{Label(title,systemImage:symbol)}
            .menuIndicator(.hidden).help(title)
    }
}
@main struct RunnerApp:App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var delegate
    @StateObject private var model=Bench()
    @StateObject private var preview=PreviewBench()
    var body:some Scene{
        Window("HarmonyRunner 0.7.5",id:"main"){
            VStack(spacing:0) {
                if model.page==0 { Dashboard(model:model) }
                else { PreviewDashboard(model:preview) }
            }.toolbar {
                ToolbarItemGroup(placement:.primaryAction) {
                    BarMenu(title:"显示",symbol:"display"){DisplayItems(preview:preview)}
                    BarMenu(title:"键盘和鼠标",symbol:"keyboard"){InputItems(preview:preview)}
                    BarMenu(title:"处理器和内存",symbol:"cpu"){ProcessorItems(preview:preview)}
                    BarMenu(title:"网络",symbol:"network"){NetworkItems(preview:preview)}
                    BarMenu(title:"导入 HAP",symbol:"shippingbox"){PackageItems(preview:preview)}
                    BarMenu(title:"实例和工具",symbol:"gearshape"){InstanceItems(model:model,preview:preview)}
                }
            }
            // In full screen the desktop has the whole display: the bar comes back while the pointer is at the top edge.
            .modifier(BarInFullScreen(hide:preview.fullScreen && preview.showPanel))
            .sheet(isPresented:$preview.editingDisplay){CustomResolution(preview:preview)}
            .onAppear {
                delegate.preview=preview;delegate.bench=model
                signal(SIGPIPE,SIG_IGN)
                NSApp.activate(ignoringOtherApps:true)
                if CommandLine.arguments.contains("--verify") {model.run()}
                else if preview.installed {
                    model.page=1
                    if CommandLine.arguments.contains("--offline-preview") {
                        preview.keepChanges=false;preview.networkEnabled=false
                        preview.launch(driverOnly:false)
                    } else if CommandLine.arguments.contains("--preview") {preview.launch(driverOnly:false)}
                }
            }
        }.defaultSize(width:900,height:720).windowResizability(.contentMinSize)
        .windowToolbarStyle(.unifiedCompact)
        .commands {
            CommandMenu("虚拟机") {
                PowerItems(model:model,preview:preview)
                Divider()
                PackageItems(preview:preview)
                Divider()
                ProcessorItems(preview:preview)
                NetworkItems(preview:preview)
                Divider()
                InstanceItems(model:model,preview:preview)
            }
            CommandMenu("显示") {DisplayItems(preview:preview)}
            CommandMenu("输入") {InputItems(preview:preview)}
        }
    }
}
