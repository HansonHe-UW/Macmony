package hr

import droidmony.Signer
import java.io.File

/**
 * Upstream's signer for the Linux guest (guest/runtime/sign.h). HarmonyOS' own check stays as it is:
 * the instance gets a key of its own, the lists of trusted publishers get it as one more, and a
 * package nobody trusted is written anew with that key's signature.
 *
 *   trust KEYS SECURITY   make the key at its first use, add it to SECURITY's lists
 *   sign  KEYS IN OUT     write IN anew as OUT, an earlier signature left out
 */
fun main(a: Array<String>) {
    when (a.getOrNull(0)) {
        "trust" -> {
            val keys = Signer.keys(File(a[1])); val dir = File(a[2])
            val added = Signer.trust(dir, keys)
            println("SIGN trust added=$added known=${Signer.trusted(dir, keys)}")
        }
        "sign" -> {
            val from = File(a[2]); val had = Signer.signed(from)
            val x = Signer.hap(from, File(a[3]), Signer.keys(File(a[1])))
            println("SIGN package bundle=${x.bundle} permissions=${x.permissions.size} had_signature=$had")
        }
        else -> { System.err.println("usage: trust KEYS SECURITY | sign KEYS IN OUT"); kotlin.system.exitProcess(2) }
    }
}
