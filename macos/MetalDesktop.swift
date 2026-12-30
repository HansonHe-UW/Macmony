import Foundation
import Metal
import MetalFX
import QuartzCore
import Virtualization

// Only Metal display callbacks count here. No raw pixels, input, application
// names or absolute times are logged. A pause is reported separately, since
// an idle desktop legitimately submits nothing for several seconds.
private final class WindowCadence: @unchecked Sendable {
    private let writer=DispatchQueue(label:"hr.presentation.samples",qos:.utility)
    private let lock=NSLock()
    private var summary:String?
    private var recordedAt=0.0
    func recent()->String? {
        lock.withLock {CACurrentMediaTime()-recordedAt<3 ? summary:nil}
    }
    private var file:FileHandle?
    private var last=0.0, start=0.0
    private var gaps=[Double]()
    private var skipped=0
    init?(url:URL?){
        guard let url,FileManager.default.createFile(atPath:url.path,contents:nil,attributes:[.posixPermissions:0o600]),
              let handle=try? FileHandle(forWritingTo:url) else {return nil}
        file=handle
        gaps.reserveCapacity(320)
    }
    private func line(_ value:String){
        try? file?.write(contentsOf:Data((value+"\n").utf8))
    }
    private func emit(){
        guard !gaps.isEmpty else {return}
        let sorted=gaps.sorted()
        let over=gaps.filter{$0>50_000}.count
        let p95=Int(sorted[Int(ceil(Double(sorted.count)*0.95))-1])
        if sorted.count>=10 {
            let text=String(format:"窗口帧间隔  %.1f ms  ·  P95  %.1f ms",
                            sorted[(sorted.count-1)/2]/1000,Double(p95)/1000)
            lock.withLock {summary=text;recordedAt=CACurrentMediaTime()}
        }
        line("WINDOW intervals=\(sorted.count) elapsedMs=\(Int((last-start)*1000)) medianUs=\(Int(sorted[(sorted.count-1)/2])) p95Us=\(p95) maxUs=\(Int(sorted.last!)) over50ms=\(over) notPresented=\(skipped)")
        gaps.removeAll(keepingCapacity:true)
        start=last;skipped=0
    }
    func record(_ timestamp:Double){
        writer.async { [self] in
            guard timestamp>0 else {skipped+=1;return}
            guard timestamp>last else {return}
            if last>0 && timestamp-last>0.5 {
                emit()
                line("WINDOW gapMs=\(Int((timestamp-last)*1000))")
                last=0
            }
            if last==0 {start=timestamp}
            else {gaps.append((timestamp-last)*1e6)}
            last=timestamp
            if last-start>=2 || gaps.count>=512 {emit()}
        }
    }
    func finish(){
        writer.async { [self] in
            emit()
            try? file?.close()
            file=nil
        }
    }
}

enum DesktopGraphics: String, CaseIterable {
    case software, metal, metalFX
    var label: String {
        switch self {
        case .software: return "软件合成"
        case .metal: return "Metal 合成"
        case .metalFX: return "MetalFX 空间放大（2×）"
        }
    }
    static let available:Bool = {
        if #available(macOS 27, *) { return MTLCreateSystemDefaultDevice() != nil }
        return false
    }()
    static let canScale:Bool = {
        guard available, let device=MTLCreateSystemDefaultDevice() else {return false}
        return MTLFXSpatialScalerDescriptor.supportsDevice(device)
    }()
}

// This is the desktop compositor, not a Vulkan driver. The guest passes native
// layer buffers and numeric geometry only. No guest shader runs on the host.
final class MetalDesktop: NSObject, VZVirtioSocketListenerDelegate, @unchecked Sendable {
    static let magic:UInt32=0x3752484d
    static let length=64<<20
    let gpu:MTLDevice
    let mode:DesktopGraphics
    let input:ScreenSize
    let output:ScreenSize
    private let buffer:MTLBuffer
    private let counter:MTLBuffer
    private let pipeline:MTLComputePipelineState
    private let commands:MTLCommandQueue
    private let color:MTLTexture
    private let result:MTLTexture
    private let scaler:MTLFXSpatialScaler?
    private let diagnostic:Bool
    private let trace:URL?
    private let listener=VZVirtioSocketListener()
    private let deviceQueue=DispatchQueue(label:"hr.metal.device")
    private let rendering=DispatchQueue(label:"hr.metal.frames",qos:.userInteractive)
    private var board:AnyObject?
    private var accepted=false
    private weak var screen:CAMetalLayer?
    private var rendered=0, shown=0
    private var active=false
    private var misses=0
    private var verified=false
    private let cadence:WindowCadence?
    var recentCadence:String? {cadence?.recent()}
    private let pipelineFX=ProcessInfo.processInfo.environment["HR_SYNC_FX"] != "1"
    private var lastOutput:MTLCommandBuffer?

    init(device:MTLDevice,size:ScreenSize,mode:DesktopGraphics,diagnostic:Bool,trace:URL?,timing:URL?=nil) throws {
        cadence=WindowCadence(url:timing)
        gpu=device
        input=size
        self.mode=mode
        self.diagnostic=diagnostic
        self.trace=trace
        let scale=mode == .metalFX ? 2:1
        let width=size.width*scale, height=size.height*scale
        output=ScreenSize(width:width,height:height)
        guard width<=3840,height<=2400,let queue=device.makeCommandQueue(),
              let memory=device.makeBuffer(length:Self.length,options:.storageModeShared),
              let stats=device.makeBuffer(length:4096,options:.storageModeShared) else {
            throw TestError("Metal 输出大小或共享内存不可用")
        }
        commands=queue
        buffer=memory
        counter=stats
        let library=try device.makeLibrary(source:Self.shader,options:nil)
        guard let kernel=library.makeFunction(name:"hrCompose") else {throw TestError("无法加载 Metal 合成器")}
        pipeline=try device.makeComputePipelineState(function:kernel)
        var fx:MTLFXSpatialScaler?
        if mode == .metalFX {
            let config=MTLFXSpatialScalerDescriptor()
            config.inputWidth=size.width;config.inputHeight=size.height
            config.outputWidth=width;config.outputHeight=height
            config.colorTextureFormat = .bgra8Unorm
            config.outputTextureFormat = .bgra8Unorm
            config.colorProcessingMode = .perceptual
            guard MTLFXSpatialScalerDescriptor.supportsDevice(device),
                  let scale=config.makeSpatialScaler(device:device) else {throw TestError("当前设备无法启用 MetalFX")}
            fx=scale
        }
        scaler=fx
        func texture(_ w:Int,_ h:Int,_ usage:MTLTextureUsage) throws -> MTLTexture {
            let desc=MTLTextureDescriptor.texture2DDescriptor(pixelFormat:.bgra8Unorm,width:w,height:h,mipmapped:false)
            desc.usage=usage
            desc.storageMode = .private
            guard let tex=device.makeTexture(descriptor:desc) else {throw TestError("无法分配 Metal 纹理")}
            return tex
        }
        let composed=try texture(size.width,size.height,[.shaderWrite,.shaderRead,fx?.colorTextureUsage ?? []])
        color=composed
        if let fx {
            result=try texture(width,height,[.shaderRead,fx.outputTextureUsage])
            fx.colorTexture=composed
            fx.outputTexture=result
        } else {result=composed}
        super.init()
        buffer.label="Virtio OHOS layers"
        color.label="OHOS composed desktop"
        if fx != nil {result.label="MetalFX 2x desktop"}
        buffer.contents().storeBytes(of:Self.magic,as:UInt32.self)
        listener.delegate=self
    }

    func listener(_ listener:VZVirtioSocketListener, shouldAcceptNewConnection connection:VZVirtioSocketConnection,
                  from socketDevice:VZVirtioSocketDevice)->Bool {
        guard !accepted else {return false}
        accepted=true
        // Never block the render queue in recv(). AppKit attaches the view
        // after the first frame, and may replace it during a full-screen switch.
        DispatchQueue.global(qos:.userInitiated).async { [self] in serve(connection) }
        return true
    }

    // The view may be replaced while entering full screen or after the first
    // frame. Redraw the retained texture without waiting for the guest to move.
    func attach(_ layer:CAMetalLayer){
        layer.device=gpu
        layer.pixelFormat = .bgra8Unorm
        layer.framebufferOnly=false
        layer.isOpaque=false
        layer.drawableSize=CGSize(width:output.width,height:output.height)
        layer.contentsGravity = .resize
        rendering.async { [self,weak layer] in
            screen=layer
            if active,let cmd=commands.makeCommandBuffer(),present(cmd){
                cmd.commit()
            }
        }
    }
    // Trial only (FrameTrial.swift): the shared region, and the window while a trial draws into it.
    var shared:MTLBuffer {buffer}
    private var lent=false
    func holdForTrial(_ on:Bool){
        rendering.sync {
            lent=on
            if !on,active,let cmd=commands.makeCommandBuffer(),present(cmd) {cmd.commit()}
        }
    }
    func presentTrial(_ texture:MTLTexture,_ cmd:MTLCommandBuffer)->Bool {
        rendering.sync {
            guard let layer=screen,texture.width==output.width,texture.height==output.height,
                  let drawable=layer.nextDrawable(),drawable.texture.width==texture.width,
                  drawable.texture.height==texture.height,let enc=cmd.makeBlitCommandEncoder() else {return false}
            enc.label="Present trial frame"
            enc.copy(from:texture,to:drawable.texture)
            enc.endEncoding()
            if let cadence {drawable.addPresentedHandler { cadence.record($0.presentedTime) }}
            cmd.present(drawable)
            return true
        }
    }
    private func present(_ cmd:MTLCommandBuffer)->Bool {
        guard let layer=screen else {return false}
        guard let drawable=layer.nextDrawable() else {return false}
        guard drawable.texture.width==output.width,drawable.texture.height==output.height else {
            if misses==0 {print("METAL layer dimensions \(drawable.texture.width)x\(drawable.texture.height) expected \(output.text)")}
            return false
        }
        guard let enc=cmd.makeBlitCommandEncoder() else {return false}
        enc.label="Present Metal desktop"
        enc.copy(from:result,to:drawable.texture)
        enc.endEncoding()
        if let cadence {drawable.addPresentedHandler { cadence.record($0.presentedTime) }}
        cmd.present(drawable)
        shown+=1
        return true
    }

    // The region stays owned by this VM. Read every control packet into
    // private host storage and bounds-check before encoding any Metal work.
    static func valid(_ words:[UInt32],sequence:UInt32)->Bool {
        guard words.count==196,words[0]==magic,words[1]==sequence,(1...12).contains(words[2]) else {return false}
        for j in 0..<Int(words[2]) {
            let i=4+16*j
            guard words[i+12]<=1,words[i+13]<=255,words[i+15]<=1 else {return false}
            for k in 4...11 where !(-32768...32768).contains(Int32(bitPattern:words[i+k])) {return false}
            if words[i+15]==1 {continue}
            let start=Int(words[i]),pitch=Int(words[i+1]),width=Int(words[i+2]),height=Int(words[i+3])
            guard (1...16384).contains(width),(1...16384).contains(height),
                  pitch>=width,pitch<=65536,start>=1024,start+height*pitch<=length/4 else {return false}
        }
        return true
    }

    private func serve(_ socket:VZVirtioSocketConnection){
        let fd=socket.fileDescriptor
        var on:Int32=1
        guard setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&on,4)==0 else {return}
        defer {
            rendering.sync {
                active=false
                lastOutput?.waitUntilCompleted()
                lastOutput=nil
                cadence?.finish()
                if let current=screen {DispatchQueue.main.async {current.isHidden=true}}
            }
            socket.close()
        }
        var words=[UInt32](repeating:0,count:196)
        var sequence:UInt32=1
        while words.withUnsafeMutableBytes({Darwin.recv(fd,$0.baseAddress!,$0.count,MSG_WAITALL)})==784 {
            guard Self.valid(words,sequence:sequence) else {break}
            sequence &+= 1
            let success:Bool=autoreleasepool {
                guard var reply=rendering.sync(execute:{draw(words)}) else {return false}
                return reply.withUnsafeMutableBytes {Darwin.send(fd,$0.baseAddress!,$0.count,0)==$0.count}
            }
            if !success {break}
        }
    }
    private func draw(_ words:[UInt32])->[UInt32]? {
        let check=diagnostic && !verified && rendered>=12
        // A later command on this queue cannot read or overwrite the private
        // color texture until the previous upscale has finished. Only hrCompose
        // uses the guest's shared buffer. Hold the reply until that read ends.
        let pipelined=pipelineFX && scaler != nil && !check && rendered>=16
        if lastOutput?.status == .error {return nil}
        let capture=MTLCaptureManager.shared()
        var tracing=false
        if check,let trace,!FileManager.default.fileExists(atPath:trace.path){
            let d=MTLCaptureDescriptor()
            d.captureObject=commands;d.destination = .gpuTraceDocument;d.outputURL=trace
            do {try capture.startCapture(with:d);tracing=true}
            catch {print("METAL capture unavailable",error.localizedDescription)}
        }
        defer {if tracing {capture.stopCapture()}}
        guard let cmd=commands.makeCommandBuffer(),let enc=cmd.makeComputeCommandEncoder() else {return nil}
        cmd.label=mode == .metalFX && !pipelined ? "HarmonyOS composition + MetalFX Spatial 2x":"HarmonyOS composition"
        enc.label="HarmonyOS HWC RGBA, crop and premultiplied alpha"
        counter.contents().storeBytes(of:UInt32(0),as:UInt32.self)
        enc.setComputePipelineState(pipeline)
        enc.setBuffer(buffer,offset:0,index:0)
        words.withUnsafeBytes {enc.setBytes($0.baseAddress!,length:$0.count,index:1)}
        enc.setBuffer(counter,offset:0,index:2)
        enc.setTexture(color,index:0)
        enc.dispatchThreads(MTLSize(width:input.width,height:input.height,depth:1),
                            threadsPerThreadgroup:MTLSize(width:16,height:16,depth:1))
        enc.endEncoding()
        let outputCommand:MTLCommandBuffer
        if pipelined {
            guard let next=commands.makeCommandBuffer() else {return nil}
            cmd.commit()
            next.label="MetalFX Spatial 2x + window"
            outputCommand=next
        } else {outputCommand=cmd}
        scaler?.encode(commandBuffer:outputCommand)
        var readback:MTLBuffer?
        if check {
            guard let blit=cmd.makeBlitCommandEncoder() else {return nil}
            blit.label="Verify reference pixels"
            func copy(_ t:MTLTexture,_ b:MTLBuffer,_ offset:Int){
                blit.copy(from:t,sourceSlice:0,sourceLevel:0,sourceOrigin:MTLOrigin(),
                          sourceSize:MTLSize(width:t.width,height:t.height,depth:1),to:b,
                          destinationOffset:offset,destinationBytesPerRow:t.width*4,destinationBytesPerImage:t.width*t.height*4)
            }
            copy(color,buffer,4096)
            if scaler != nil {
                readback=gpu.makeBuffer(length:output.width*output.height*4,options:.storageModeShared)
                if let target=readback {copy(result,target,0)}
            }
            blit.endEncoding()
        }
        let didShow=lent ? false:present(outputCommand)
        if !diagnostic && !lent {
            misses=didShow ? 0:misses+1
            if (screen != nil && misses>=90) || misses>=240 {return nil}
        }
        outputCommand.commit()
        cmd.waitUntilCompleted()
        if lastOutput?.status == .error {return nil}
        lastOutput=pipelined ? outputCommand:nil
        guard cmd.status == .completed else {print("METAL failed",cmd.error as Any);return nil}
        let visible=counter.contents().load(as:UInt32.self)
        let us=UInt32(clamping:Int(max(0,cmd.gpuEndTime-cmd.gpuStartTime)*1e6))
        if check && visible>0 {
            if scaler != nil {
                guard let readback else {return nil}
                let n=output.width*output.height
                let raw=readback.contents().bindMemory(to:UInt32.self,capacity:n)
                var lit=0
                for i in 0..<n where raw[i]&0xffffff != 0 {lit+=1}
                print("METALFX GPU readback \(output.text) nonblack=\(lit)")
                guard lit>0 else {return nil}
            }
            print("METAL GPU=\(gpu.name) mode=\(mode.rawValue) frame=\(words[1]) completed gpuUs=\(us) captured=\(tracing)")
            verified=true
        }
        active=true
        rendered+=1
        return [Self.magic,words[1],visible,check ? 1:0,us,UInt32(output.width),UInt32(output.height),didShow ? UInt32(clamping:shown):0]
    }

    private static let shader = """
    #include <metal_stdlib>
    using namespace metal;
    struct Layer { uint word,pitch,width,height; int4 dst,crop; uint opaque,opacity,color,solid; };
    struct Frame {uint magic,seq,count,pad; Layer layers[12];};
    kernel void hrCompose(device const uint *pixels [[buffer(0)]],constant Frame& frame [[buffer(1)]],
                         device atomic_uint *lit [[buffer(2)]],texture2d<float,access::write> out [[texture(0)]],
                         uint2 xy [[thread_position_in_grid]],uint lane [[thread_index_in_simdgroup]]) {
        uint3 rgb=0;
        for(uint i=0;i<frame.count;i++){
            constant Layer& l=frame.layers[i];
            int2 pos=int2(xy)-l.dst.xy;
            if(!l.opacity||any(pos<0)||any(pos>=l.dst.zw)||any(l.dst.zw>16384))continue;
            uint c=l.color;
            if(!l.solid){
                int2 uv=clamp(l.crop.xy+pos*l.crop.zw/l.dst.zw,int2(0),int2(l.width,l.height)-1);
                c=pixels[l.word+uint(uv.y)*l.pitch+uint(uv.x)];
            }
            uint a=l.opaque ? 255u : c>>24;
            if(!a)continue;
            uint3 s=uint3(c,c>>8,c>>16)&255u;
            uint inverse=255u-(a*l.opacity+127u)/255u;
            rgb=min((s*l.opacity+rgb*inverse+127u)/255u,uint3(255));
        }
        uint sum=simd_sum(uint(any(rgb!=0u)));
        if(lane==0 && sum)atomic_fetch_add_explicit(lit,sum,memory_order_relaxed);
        out.write(float4(float3(rgb)*(1.f/255.f),1.f),xy);
    }
    """
}

@available(macOS 27, *)
extension MetalDesktop: VZCustomVirtioDeviceConfigurationDelegate, VZCustomVirtioDeviceDelegate {
    func configure(_ cfg:VZVirtualMachineConfiguration){
        let card=VZCustomVirtioDeviceConfiguration()
        card.deviceID=0x7f
        card.pciClassID=0xff
        card.pciSubclassID=0
        card.virtioQueueCount=1
        card.provider=VZCustomVirtioDeviceDelegateProvider(deviceQueue:deviceQueue,delegate:self)
        card.sharedMemoryRegions=[VZVirtioSharedMemoryRegionConfiguration(regionID:0,size:UInt64(Self.length))]
        cfg.customVirtioDevices=[card]
    }
    func customVirtioConfiguration(_ configuration:VZCustomVirtioDeviceConfiguration,didCreateDevice device:VZCustomVirtioDevice){
        deviceQueue.async { [self] in
            board=device
            device.delegate=self
        }
    }
    // VZ only accepts mapMemory after the VM entered its running state.
    @MainActor func start(_ socket:VZVirtioSocketDevice) async {
        socket.setSocketListener(listener,forPort:5052)
        await withCheckedContinuation { (done:CheckedContinuation<Void,Never>) in
            deviceQueue.async { [self] in
                guard let device=board as? VZCustomVirtioDevice,let region=device.sharedMemoryRegions.first else {
                    done.resume();return
                }
                region.mapMemory(buffer.contents(),atOffset:0,size:UInt64(Self.length)){error in
                    if let error {print("METAL shared memory",error.localizedDescription)}
                    done.resume()
                }
            }
        }
    }
}
