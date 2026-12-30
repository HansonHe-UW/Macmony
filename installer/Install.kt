package hr

import droidmony.*
import droidmony.Record
import java.io.File
import java.io.RandomAccessFile
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.util.zip.GZIPInputStream

private const val MODEL="HAD-W24"
private const val CODE="20700105"
private const val BYTES=11960779168L
private const val APP="0.2.0"
private val devices=File("/data")
private val parts=File("/opt/hr/msh.bin")
private fun archive()=GZIPInputStream(parts.inputStream().buffered())
private fun sha(file:File):String {
    val digest=MessageDigest.getInstance("SHA-256")
    file.inputStream().buffered().use { s ->
        val buf=ByteArray(1024*1024)
        while(true) { val n=s.read(buf); if(n<0)break; digest.update(buf,0,n) }
    }
    return digest.digest().joinToString(""){"%02x".format(it)}
}
private fun identify(source: Source): Pack {
    val pack=Firmware.look(source)
    check(pack.model==MODEL) { "unsupported model "+pack.model.take(40) }
    check(pack.code.trim()==CODE) { "unsupported firmware "+pack.version.take(40) }
    check(source.size==BYTES && pack.at>=0 && pack.packed in 1..(BYTES-pack.at) && pack.size==16666632208L) {
        "package size does not match supported release"
    }
    println("MATCH "+pack.model+" "+pack.version+" compressed="+pack.packed)
    return pack
}
private fun requireInstance(dir:File) {
    val root=dir.resolve("root")
    check(Firmware.kind(root)=="pc") { "not a 2in1 system" }
    for(path in listOf("system/bin/init","system/lib/ld-musl-aarch64.so.1","system/lib/ld-musl-aarch64.so.1.stubs","dev/msh_tee/huks/root","vendor/etc/init.msh.cfg")){
        check(root.resolve(path).isFile){"missing $path"}
    }
    check(dir.resolve("recovery").isDirectory && dir.resolve("original").isDirectory)
    check(dir.resolve("config").isFile && Settings(dir.resolve("config").readText())[Identity.SERIAL].isNotBlank())
    val r=Record.read(dir)
    check(r[Record.CODES]==MODEL && r[Record.PACKAGE]=="7.0.0.105")
    check(r[Record.PARTS]==sha(parts).take(16))
    check(r["runtime.sha256"]==sha(File("/opt/hr/runtime")))
    println("INSTANCE verified model=$MODEL version="+r[Record.VERSION])
}
private fun install(source: Source, pack: Pack) {
    val final=devices.resolve("pc")
    check(!final.exists()){"existing instance protected"}
    check(devices.usableSpace>=Firmware.room("pc").first){"insufficient space"}
    val dir=devices.resolve(".new")
    check(dir.mkdir()){"pending instance already exists"}
    val root=dir.resolve("root")
    check(root.mkdir())
    val images=mutableListOf<String>()
    var block=-1L
    Firmware.unpack(source,pack,dir,{offset->
        if(offset/500000000!=block){block=offset/500000000;println("progress "+offset*100/pack.packed+"%")}
    }) { name,file ->
        check(name in Firmware.wanted && name !in images)
        println("PARTITION $name bytes="+file.length()+" sha256=match")
        images.add(name)
        if(name.startsWith("updater")){
            Firmware.ramdisk(file,dir.resolve("recovery").also{it.mkdirs()})
        } else {
            val system=name=="system"
            val proc=ProcessBuilder("/opt/hr/image",file.path,if(system)"system" else "",if(system)"" else "/$name",root.path,
                "/sys_prod/variant/region_comm/china/ai_model/llm").inheritIO().start()
            check(proc.waitFor()==0){"unpack failure: $name"}
        }
        check(file.delete())
    }
    check(images.containsAll(listOf("system","vendor","sys_prod","chip_prod")))
    check(Firmware.kind(root)=="pc"){"not a PC firmware"}
    println("ADAPT overlay")
    Firmware.adjust(dir,"pc",::archive).forEach{println("note $it")}
    archive().use{Firmware.lay(it,"recovery",dir.resolve("recovery"))}
    Chip.provision(root.resolve("dev/msh_tee"))
    val config=Fleet.adopt("","pc","MateBook Pro")
    config[Fleet.VERSION]="7.0.0.105 SP10"; config[Fleet.MODEL]="MateBook Pro"
    dir.resolve("config").writeText(config.toString())
    val r=Settings()
    r[Record.MADE]=System.currentTimeMillis().toString()
    r[Record.MADE_APP]=APP; r[Record.APP]=APP
    r[Record.LEVEL]=Upgrade.LEVEL.toString(); r[Record.MADE_LEVEL]=r[Record.LEVEL]
    r[Record.PARTS]=sha(parts).take(16); r[Record.MADE_PARTS]=r[Record.PARTS]
    r[Record.KERNEL]=System.getProperty("os.version");r[Record.WAY]="file";r[Record.KIND]="pc"
    r[Record.VERSION]=config[Fleet.VERSION];r[Record.MODEL]=config[Fleet.MODEL]
    r[Record.CODES]=pack.model;r[Record.PACKAGE]=pack.version;r[Record.SIZE]=pack.size.toString()
    r[Record.SOURCE]=pack.offer!!.id
    r["runtime.sha256"]=sha(File("/opt/hr/runtime"))
    r["partitions"]=images.joinToString(",")
    Record.write(dir,r)
    requireInstance(dir)
    Files.move(dir.toPath(),final.toPath(),StandardCopyOption.ATOMIC_MOVE)
    println("COMMIT OK")
}
fun main(args:Array<String>) {
    when(args.firstOrNull()){
        "verify"->requireInstance(devices.resolve("pc"))
        "check","install" -> RandomAccessFile(if(args[0]=="check")args[1] else "/input/update.zip","r").use {
            val s=FileSource(it.channel)
            val pack=identify(s)
            if(args[0]=="install")install(s,pack)
        }
        "selftest" -> {
            check(System.getProperty("os.arch")=="aarch64")
            check(sha(File("/opt/hr/runtime")).startsWith("b22299b3"))
            println("JVM and runtime OK")
        }
        else -> error("expected check, install, selftest or verify")
    }
}
