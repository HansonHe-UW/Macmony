"""Offline checks of a fresh serial log, with no additional web requests."""
from pathlib import Path
import argparse
import ipaddress
import re

def require(ok,reason):
    if not ok:
        raise ValueError(reason)

def check_serial(text,offline=False):
    if offline:
        require("adapters=0 dhcp=0" in text,"host did not confirm a disconnected VM")
        require("LINUX network_devices=0 eth0=0" in text,"unexpected network device")
        require("NETWORK run/net" not in text,"unexpected network publication")
        require("Power down" in text,"incomplete test")
        return
    require("adapters=1 dhcp=1" in text,"expected a desktop NIC")
    require("LINUX interface=eth0" in text,"no Linux eth0 device")
    require("NETWORK source device=eth0 address=1 mask=1 route=1 pnp_dns=1" in text,"lease fallback was used")
    record=re.search(r"^NETWORK eth0 ip=([\d.]+)/(\d+) mask=([\d.]+) gateway=([\d.]+) dns=([\d.]+)$",text,re.M)
    require(record,"no lease")
    ip,bits,mask,gw,dns=record.groups()
    require(ipaddress.IPv4Interface(f"{ip}/{bits}").netmask==ipaddress.IPv4Address(mask),"mask mismatch")
    def number(a):
        return int.from_bytes(ipaddress.IPv4Address(a).packed,"little")
    fields=f"{number(ip)} {bits} {number(gw)} {number(dns)}"
    states=re.findall(r"^NETWORK run/net verified=2 (.+)$",text,re.M)
    require(states==[f"{fields} {i}" for i in [1,0,1]],"wrong encoding or missing state changes")
    require("NETWORK sysfs=4 ethernet_config=1" in text,"Ethernet profile not installed")
    require("OHOS HTTPS library=/system/lib64/platformsdk/libcurl_shared.z.so url=https://example.com/ rc=0 status=200 verify=0 bytes=" in text,"missing HTTPS result")
    require(re.search(r"status=200 verify=0 bytes=[1-9]\d*",text),"empty HTTPS result")
    require("SESSION boot complete" in text and "Power down" in text,"incomplete boot or shutdown")
    require("fault: " not in text and "SESSION services stopped" not in text,"new guest fault")
    require(re.findall(r"^OHOS eth0 flags=0x[0-9a-f]+ running=([01])",text,re.M)==["1","0","1"],"missing guest link transitions")
    require(re.findall(r"^OHOS eth0 .* ip=(\S+)",text,re.M)==[ip,"none",ip],"unexpected OHOS addresses")
    require(re.findall(r"^NETPROBE tick=(\d+) exit=0",text,re.M)==["25","48","65"],"probe execution failed")
    states=re.findall(r"^OHOS default has_rc=(\d+) active=([01])",text,re.M)
    if len(states)==3 and all(code=="201" for code,_ in states):
        print("NetConn permission denied (201). Verify the setup UI separately.")
    else:
        require(states==[("0","1"),("0","0"),("0","1")],"default network transitions missing")

if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("log",type=Path)
    ap.add_argument("--offline",action="store_true")
    opts=ap.parse_args()
    try:check_serial(opts.log.read_text(errors="replace"),opts.offline)
    except ValueError as error:raise SystemExit(str(error))
    print("OK: network isolation" if opts.offline else "OK: lease, both copies, OHOS eth0 link transitions and HTTPS")
