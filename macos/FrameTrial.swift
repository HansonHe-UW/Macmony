import Foundation
import Metal
import Virtualization

// Trial only, HR_FRAME_TRIAL=1: what would a frame cost if the guest sent what to draw and the Mac drew it?
// The guest sends rectangles (numbers only: place, size, colour, a cell of a test atlas) and, for some frames,
// atlas pixels. They are drawn in one Metal pass into a texture that stays on the GPU and, in a window, goes
// straight to the screen. Nothing is read back. No guest shader, path or handle is accepted.
// The records come either over the socket or from the upper part of the compositor's shared region.
final class FrameTrial:NSObject,VZVirtioSocketListenerDelegate,@unchecked Sendable {
    static let magic:UInt32=0x31545248
    static let port:UInt32=5055
    static let record=512, maxDraws=8192, maxUpload=1<<20
    static let slot=maxDraws*record+maxUpload   // 5 MiB: records, then atlas pixels
    static let sharedAt=40<<20, slots=3
    let listener=VZVirtioSocketListener()
    private let gpu:MTLDevice
    private let commands:MTLCommandQueue
    private let pipeline:MTLRenderPipelineState
    private let atlas:MTLTexture
    private let target:MTLTexture
    private let sampler:MTLSamplerState
    private let own:MTLBuffer
    private let desktop:MetalDesktop
    private let inFlight=DispatchSemaphore(value:2)
    private let lock=NSLock()
    private var busy=false
    private var lastGPU:UInt32=0

    init(_ device:MTLDevice,desktop:MetalDesktop) throws {
        gpu=device
        self.desktop=desktop
        let lib=try device.makeLibrary(source:Self.shader,options:nil)
        let d=MTLRenderPipelineDescriptor()
        d.vertexFunction=lib.makeFunction(name:"trialVertex")
        d.fragmentFunction=lib.makeFunction(name:"trialFragment")
        let c=d.colorAttachments[0]!
        c.pixelFormat = .bgra8Unorm
        c.isBlendingEnabled=true
        c.sourceRGBBlendFactor = .one;c.sourceAlphaBlendFactor = .one
        c.destinationRGBBlendFactor = .oneMinusSourceAlpha;c.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        pipeline=try device.makeRenderPipelineState(descriptor:d)
        func texture(_ w:Int,_ h:Int,_ usage:MTLTextureUsage,_ mode:MTLStorageMode) throws -> MTLTexture {
            let t=MTLTextureDescriptor.texture2DDescriptor(pixelFormat:.bgra8Unorm,width:w,height:h,mipmapped:false)
            t.usage=usage;t.storageMode=mode
            guard let made=device.makeTexture(descriptor:t) else {throw TestError("trial texture")}
            return made
        }
        let sheet=try texture(1024,1024,.shaderRead,.shared)
        var pixels=[UInt32](repeating:0,count:1024*1024)
        for y in 0..<1024 {
            for x in 0..<1024 {
                let dx=Double(x%16)-7.5,dy=Double(y%24)-11.5
                let a=UInt32(max(0,min(255,(9-(dx*dx/1.6+dy*dy/3.4).squareRoot()*2.2)*60)))
                pixels[y*1024+x]=a<<24|a<<16|a<<8|a
            }
        }
        pixels.withUnsafeBytes {sheet.replace(region:MTLRegionMake2D(0,0,1024,1024),mipmapLevel:0,withBytes:$0.baseAddress!,bytesPerRow:4096)}
        atlas=sheet
        target=try texture(desktop.output.width,desktop.output.height,[.renderTarget,.shaderRead],.private)
        let s=MTLSamplerDescriptor()
        s.minFilter = .linear;s.magFilter = .linear
        guard let q=device.makeCommandQueue(),let state=device.makeSamplerState(descriptor:s),
              let memory=device.makeBuffer(length:Self.slot,options:.storageModeShared),
              Self.sharedAt+Self.slots*Self.slot<=MetalDesktop.length else {throw TestError("trial setup")}
        commands=q;sampler=state;own=memory
        // A test atlas: a white dot in each 16 x 24 cell, soft at the edge.
        target.label="Trial: guest draw list";atlas.label="Trial atlas"
        super.init()
        listener.delegate=self
    }
    func listener(_ listener:VZVirtioSocketListener,shouldAcceptNewConnection connection:VZVirtioSocketConnection,
                  from socketDevice:VZVirtioSocketDevice)->Bool {
        lock.lock();defer {lock.unlock()}
        guard !busy else {return false}
        busy=true
        DispatchQueue.global(qos:.userInteractive).async { [self] in
            desktop.holdForTrial(true)
            serve(connection.fileDescriptor)
            // Let the last frames finish before the desktop takes the window back.
            for _ in 0..<2 {inFlight.wait()}
            for _ in 0..<2 {inFlight.signal()}
            desktop.holdForTrial(false)
            connection.close()
            lock.lock();busy=false;lock.unlock()
        }
        return true
    }
    private func all(_ fd:Int32,_ p:UnsafeMutableRawPointer,_ n:Int,send:Bool=false)->Bool {
        var at=0
        while at<n {
            let r=send ? Darwin.send(fd,p+at,n-at,0):Darwin.recv(fd,p+at,n-at,0)
            if r<0 && errno==EINTR {continue}
            guard r>0 else {return false}
            at+=r
        }
        return true
    }
    private func serve(_ fd:Int32){
        var on:Int32=1
        setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&on,4)
        var head=[UInt32](repeating:0,count:8)
        var first=true
        while head.withUnsafeMutableBytes({all(fd,$0.baseAddress!,32)}) {
            let draws=Int(head[2]),upload=Int(head[3]),shared=head[4]==1,wait=head[5]==0,place=Int(head[6])
            let w=Int(head[7]&0xffff),h=Int(head[7]>>16)
            guard head[0]==Self.magic,(1...Self.maxDraws).contains(draws),upload<=Self.maxUpload,upload%4096==0,
                  head[4]<=1,head[5]<=1,place<Self.slots,w>0,h>0 else {return}
            let began=DispatchTime.now().uptimeNanoseconds
            let records:MTLBuffer,offset:Int
            if shared {
                records=desktop.shared;offset=Self.sharedAt+place*Self.slot
            } else {
                records=own;offset=0
                guard all(fd,own.contents(),draws*Self.record),
                      upload==0 || all(fd,own.contents()+Self.maxDraws*Self.record,upload) else {return}
            }
            inFlight.wait()
            if upload>0 {
                // As a glyph cache is filled: pixels from the guest into a part of a texture.
                atlas.replace(region:MTLRegionMake2D(0,0,1024,upload/4096),mipmapLevel:0,
                              withBytes:records.contents()+offset+Self.maxDraws*Self.record,bytesPerRow:4096)
            }
            let pass=MTLRenderPassDescriptor()
            pass.colorAttachments[0].texture=target
            pass.colorAttachments[0].loadAction=first ? .clear:.load
            pass.colorAttachments[0].storeAction = .store
            first=false
            guard let cmd=commands.makeCommandBuffer(),let enc=cmd.makeRenderCommandEncoder(descriptor:pass) else {
                inFlight.signal();return
            }
            cmd.label="Trial frame"
            var size=SIMD2<Float>(Float(w),Float(h))
            enc.setRenderPipelineState(pipeline)
            enc.setVertexBuffer(records,offset:offset,index:0)
            enc.setVertexBytes(&size,length:8,index:1)
            enc.setFragmentTexture(atlas,index:0)
            enc.setFragmentSamplerState(sampler,index:0)
            enc.drawPrimitives(type:.triangle,vertexStart:0,vertexCount:6,instanceCount:draws)
            enc.endEncoding()
            let shown=desktop.presentTrial(target,cmd)
            cmd.addCompletedHandler { [self] done in
                lock.lock();lastGPU=UInt32(clamping:Int(max(0,done.gpuEndTime-done.gpuStartTime)*1e6));lock.unlock()
                inFlight.signal()
            }
            cmd.commit()
            if wait {cmd.waitUntilCompleted()}
            lock.lock();let gpuTime=lastGPU;lock.unlock()
            let spent=UInt32(clamping:Int((DispatchTime.now().uptimeNanoseconds-began)/1000))
            var reply:[UInt32]=[Self.magic,head[1],gpuTime,spent,shown ? 1:0,0,0,0]
            guard reply.withUnsafeMutableBytes({all(fd,$0.baseAddress!,32,send:true)}) else {return}
        }
    }
    private static let shader = """
    #include <metal_stdlib>
    using namespace metal;
    struct Point {float4 position [[position]];float2 uv;float4 color;uint textured [[flat]];};
    vertex Point trialVertex(uint vid [[vertex_id]],uint iid [[instance_id]],
                             const device uint *words [[buffer(0)]],constant float2& size [[buffer(1)]]){
        const device uint *r=words+iid*128;
        float2 corner=float2(vid==1||vid==2||vid==4,vid==2||vid==4||vid==5);
        float2 origin=float2(int(r[0]<<16)>>16,int(r[0])>>16);
        float2 extent=float2(r[1]&0xffffu,r[1]>>16);
        float2 p=(origin+corner*extent)/size*2-1;
        Point o;
        o.position=float4(p.x,-p.y,0,1);
        o.uv=mix(float2(r[2]&0xffffu,r[2]>>16),float2(r[3]&0xffffu,r[3]>>16),corner)/1024;
        o.color=float4(r[4]&255u,(r[4]>>8)&255u,(r[4]>>16)&255u,r[4]>>24)/255;
        o.textured=r[5]&1u;
        return o;
    }
    fragment float4 trialFragment(Point in [[stage_in]],texture2d<float> atlas [[texture(0)]],sampler s [[sampler(0)]]){
        float4 c=in.color;
        if(in.textured)c*=atlas.sample(s,in.uv).a;
        return c;
    }
    """
}
