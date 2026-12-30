"""Validate a single diagnostic BOOT, including its final raw frame.

No OCR or interaction inference. A passing result means the service survived
the sample and delivered non-black pixels after startup.
"""
import re

def check(path):
    body = path.read_text(errors='replace')
    def require(test, message):
        if not test:
            raise ValueError(message)

    for signal in ('SESSION renderer stopped', 'Child process render_service(pid ',
                   'SESSION services stopped', 'SceneBoard exits', 'springMotion',
                   'VIDEO layout error', 'BOOT stopped', 'Reason:Signal:SIGSEGV',
                   'createGraphicsPipelines failed', 'SPIR-V parsing FAILED'):
        require(signal not in body, signal)
    faults = re.findall(r'^fault: (.+)',body,re.M)
    require(not faults, 'new guest faults: '+', '.join(faults))
    require('BINDER datagram queue' in body,'missing guest Binder configuration')
    require('All boot events are fired' in body,'incomplete boot')
    require('key: bootevent.launcher.ready' in body,'missing launcher.ready')
    require('key: bootevent.wms.ready' in body,'missing wms.ready')
    require('Power down' in body,'missing poweroff')
    samples=re.findall(r'^BOOT (\d+)s (.+)',body,re.M)
    require(len(samples)>=3,'too few service samples')
    for sec, sample in samples[-3:]:
        for service in ('render_service','ohos.sceneboard','composer_host'):
            require(service in sample, f'{service} absent at {sec}s')
    raw=path.with_suffix('.rgba').read_bytes()
    require(len(raw)==1280*720*4,'incomplete frame')
    visible=sum(bool(r|g|b) for r,g,b in zip(raw[0::4],raw[1::4],raw[2::4]))
    require(visible>0,'black frame')
    print('OK: services, boot events, poweroff and',visible,'visible pixels. Check UI manually.')

