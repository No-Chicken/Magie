"""Independent legal Wasm: variable bulk cost under the same instruction budget."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/"tinyrt/tests/runtime"))
from make_fixtures import u, s, sec, c, call

def module(length):
    types=u(4)+b"".join(b"\x60"+u(n)+b"\x7f"*n+b"\x01\x7f" for n in (1,2,4,0))
    imports=u(2)+s("tinyrt")+s("draw_clear")+b"\0\0"+s("tinyrt")+s("kv_set")+b"\0\1"
    exports=u(3)+b"".join(s(name)+b"\0"+u(i) for name,i in (("tinyrt_init",2),("tinyrt_event",3),("tinyrt_render",4)))
    # Count completed fills through the bounded RAM callback. Never run on a board.
    event=b"\x03\x40"+c(0)+c(7)+c(length)+b"\xfc\x0b\x00"+c(0)+c(1)+call(1)+b"\x1a\x0c\x00\x0b"+c(0)
    code=[c(0),event,c(0)+call(0)+b"\x1a"+c(0)]
    bodies=u(3)+b"".join(u(len(b)+2)+b"\0"+b+b"\x0b" for b in code)
    return b"\0asm\1\0\0\0"+sec(1,types)+sec(2,imports)+sec(3,b"\3\1\2\3")+sec(5,b"\1\1\x10\x10")+sec(7,exports)+sec(10,bodies)

if __name__=="__main__":
    out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
    for name,length in (("empty",0),("bulk",1048576)):
        (out/(name+".wasm")).write_bytes(module(length))
