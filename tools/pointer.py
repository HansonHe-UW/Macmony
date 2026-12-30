"""Keep one-to-one movement on a VM tablet, including the static PC curves."""
import json
import sys
from pathlib import Path

def pc_config(source):
    curves = json.loads(source.read_text())
    for name in ('PCMouse', 'SoftPcProMouse', 'HardPcProMouse'):
        for curve in curves[name]:
            count = len(curve['speeds'])
            curve['slopes'] = [1.0]*count
            curve['diff_nums'] = [0.0]*count
    return curves

if __name__ == '__main__':
    source = Path('upstream/Droidmony/overlay/multimodalinput/pointer_motion_acceleration_config.json')
    Path(sys.argv[1]).write_text(json.dumps(pc_config(source), separators=(',', ': '))+'\n')
