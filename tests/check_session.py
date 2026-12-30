from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"installer"))
from validation import check

if __name__=='__main__':
    try:
        check(Path(sys.argv[1]))
    except (ValueError,OSError) as error:
        raise SystemExit(str(error))
