import Foundation
import Metal
import Virtualization

// RenderService's vkCmdDrawImageEffectHUAWEI only. No arbitrary guest code,
// shader modules or paths are accepted. Input and output are linear RGBA16F.
final class VulkanEffects:NSObject,VZVirtioSocketListenerDelegate,@unchecked Sendable {
    let listener=VZVirtioSocketListener()
    let gpu:MTLDevice
    private let pipeline:MTLComputePipelineState
    private let commands:MTLCommandQueue
    private let slots=DispatchSemaphore(value:4)
    init(_ gpu:MTLDevice) throws {
        self.gpu=gpu
        let lib=try gpu.makeLibrary(source:Self.shader,options:nil)
        guard let kernel=lib.makeFunction(name:"hrGaussian"),let q=gpu.makeCommandQueue() else {
            throw TestError("Metal Gaussian unavailable")
        }
        pipeline=try gpu.makeComputePipelineState(function:kernel)
        commands=q
        super.init()
        listener.delegate=self
    }
    func listener(_ listener:VZVirtioSocketListener,shouldAcceptNewConnection connection:VZVirtioSocketConnection,
                  from socketDevice:VZVirtioSocketDevice)->Bool {
        guard slots.wait(timeout:.now()) == .success else {return false}
        DispatchQueue.global(qos:.userInitiated).async { [self] in
            defer {connection.close();slots.signal()}
            run(connection.fileDescriptor)
        }
        return true
    }
    private func transfer(_ fd:Int32,_ ptr:UnsafeMutableRawPointer,_ n:Int,send:Bool=false)->Bool{
        var pos=0
        while pos<n {
            let address=ptr.advanced(by:pos)
            let r=send ? Darwin.send(fd,address,n-pos,0) : Darwin.read(fd,address,n-pos)
            if r<0 && errno==EINTR {continue}
            guard r>0 else {return false}
            pos+=r
        }
        return true
    }
    private func run(_ fd:Int32){
        var on:Int32=1
        guard setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&on,4)==0 else {return}
        var args=[UInt32](repeating:0,count:8)
        var src:MTLBuffer?,scratch:MTLBuffer?
        var count=0
        while args.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,32)}) {
            let w=Int(args[1]),h=Int(args[2])
            guard args[0]==0x31425248,(1...16384).contains(w),(1...16384).contains(h),w*h<=1024*1024,
                  args[3]<=48,args[4]<=48 else {return}
            let bytes=w*h*8
            if (src?.length ?? 0)<bytes {
                src=gpu.makeBuffer(length:bytes,options:.storageModeShared)
                scratch=gpu.makeBuffer(length:bytes,options:.storageModePrivate)
            }
            guard let a=src,let b=scratch,transfer(fd,a.contents(),bytes) else {return}
            let micros:UInt32?=autoreleasepool {
                guard let cmd=commands.makeCommandBuffer() else {return nil}
                cmd.label="vkCmdDrawImageEffectHUAWEI / Gaussian XY"
                for pass in 0...1 {
                    let sigma=Float(bitPattern:args[5+pass])
                    guard sigma.isFinite,sigma>0 else {return nil}
                    let taps=Int(args[3+pass])
                    let radius=taps+(taps&1)
                    var weights=[Float](repeating:1,count:radius+1)
                    var sum:Float=1
                    for i in 0..<radius {
                        let d=Float(i+1)/sigma
                        weights[i+1]=expf(-0.5*d*d)
                        sum+=2*weights[i+1]
                    }
                    for i in weights.indices {weights[i]/=sum}
                    var info=SIMD4<UInt32>(args[1],args[2],UInt32(radius),UInt32(pass))
                    guard let enc=cmd.makeComputeCommandEncoder() else {return nil}
                    enc.label=pass==0 ? "HPS horizontal":"HPS vertical"
                    enc.setComputePipelineState(pipeline)
                    enc.setBuffer(pass==0 ? a:b,offset:0,index:0)
                    enc.setBuffer(pass==0 ? b:a,offset:0,index:1)
                    enc.setBytes(&info,length:16,index:2)
                    weights.withUnsafeBytes{enc.setBytes($0.baseAddress!,length:$0.count,index:3)}
                    enc.dispatchThreads(MTLSize(width:w,height:h,depth:1),threadsPerThreadgroup:MTLSize(width:16,height:16,depth:1))
                    enc.endEncoding()
                }
                cmd.commit()
                cmd.waitUntilCompleted()
                guard cmd.status == .completed else {return nil}
                return UInt32(clamping:Int(max(0,cmd.gpuEndTime-cmd.gpuStartTime)*1e6))
            }
            guard let micros else {return}
            count+=1
            if count<=3 || count%80==0 {print("VKEFFECT GPU=\(gpu.name) completed=\(count) size=\(w)x\(h) gpuUs=\(micros)")}
            var ack=[args[0],micros]
            guard ack.withUnsafeMutableBytes({transfer(fd,$0.baseAddress!,8,send:true)}),
                  transfer(fd,a.contents(),bytes,send:true) else {return}
        }
    }

    private static let shader="""
    #include <metal_stdlib>
    using namespace metal;
    kernel void hrGaussian(device const half4 *src [[buffer(0)]],device half4 *dst [[buffer(1)]],
                           constant uint4 &info [[buffer(2)]],constant float *weight [[buffer(3)]],
                           uint2 p [[thread_position_in_grid]]){
        uint at=p.y*info.x+p.x;
        uint step=info.w ? info.x:1u;
        uint lane=info.w ? p.y:p.x;
        uint limit=(info.w ? info.y:info.x)-1u-lane;
        float4 color=float4(src[at])*weight[0];
        for(uint i=1;i<=info.z;i++){
            float4 pre=float4(src[at-min(lane,i)*step]);
            float4 post=float4(src[at+min(limit,i)*step]);
            color+=(pre+post)*weight[i];
        }
        dst[at]=half4(color);
    }
    """
}
