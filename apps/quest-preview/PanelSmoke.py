"""Run against an isolated, default-layout editor fixture on Windows."""
import argparse
import ctypes
import os
from pathlib import Path
import socket
import struct
import subprocess
import time

def read(stream, size):
    data = stream.read(size)
    if len(data) != size:
        raise EOFError('Editor closed the panel stream')
    return data

def check_frame(data):
    width, height, left, top, right, bottom, commands, vertices = struct.unpack_from('<8I',data)
    assert 0 <= left <= right <= width and 0 <= top <= bottom <= height
    assert len(data) == 32 + 20*(commands+vertices)
    cursor = 32
    inspector = 0
    hierarchy = 0
    for _ in range(commands):
        x,y,r,b,n = struct.unpack_from('<5I',data,cursor)
        assert x < r <= width and y < b <= height and n%3 == 0
        if r <= left and y >= top and b <= bottom:
            hierarchy += n
        if x >= right and y >= top and b <= bottom:
            inspector += n
        cursor += (1+n)*20
    assert cursor == len(data)
    return (width,height,left,top,right,bottom), inspector, hierarchy

def exercise(peer):
    peer.settimeout(8)
    peer.sendall(b'HLN2')
    deadline = time.monotonic()+15
    frames = 0
    atlas = False
    baseline = 0
    with peer.makefile('rb') as stream:
        while time.monotonic()<deadline:
            a,n=struct.unpack('!II',read(stream,8))
            assert a<=67108872 and n<=8388608
            if a:
                w,h=struct.unpack_from('<II',read(stream,a))
                assert w*h+8 == a
                atlas=True
            event=b''
            if n:
                bounds, count, objects = check_frame(read(stream,n))
                w,h,left,top,right,bottom=bounds
                if left and bottom:
                    assert atlas
                    frames+=1
                    if frames==5:
                        print('Workspace bounds',bounds,'inspector vertices',count)
                        baseline=count
                        rows=objects
                    if frames in (6,7,9):
                        # First hierarchy object, under the project root.
                        action={6:0,7:1,9:2}[frames]
                        event=struct.pack('!III',action,round(120*65535/w),round((top+134)*65535/h))
                    if frames == 16:
                        assert count>baseline+100, 'Selection failed'
                        print('Selection changed Inspector geometry to',count,'vertices')
                    if frames in (18,19,21):
                        action={18:0,19:1,21:2}[frames]
                        event=struct.pack('!III',action,round(120*65535/w),round((top+80)*65535/h))
                    if frames in (25,26):
                        event=struct.pack('!III',5,ord('z'),0)
                    if frames==35:
                        print('Hierarchy geometry before/after typing',rows,objects)
                        assert objects < rows*.75, 'Text input failed'
                    # Clear the search, then hold a row over another without dropping it there.
                    if frames in (36,39):
                        event=struct.pack('!III',5,8,0)
                    if frames in (45,46,49,53,57,61,65,69,73,77,80,83):
                        action={46:1,83:2}.get(frames,0)
                        y=134 if frames<49 or frames>=80 else 179
                        event=struct.pack('!III',action,round(120*65535/w),round((top+y)*65535/h))
                    if frames==44:
                        restored=objects
                        assert restored>rows*.80, 'Backspace did not restore hierarchy'
                        drag=[]
                    if 54<=frames<78:
                        drag.append(objects)
                    if frames==88:
                        print('Hierarchy drag geometry range',min(drag),max(drag),'over',len(drag),'frames')
                        assert min(drag)>0 and max(drag)-min(drag)<300, 'Unstable drag feedback'
                        return
            peer.sendall(struct.pack('!I',int(bool(event)))+event)
    raise TimeoutError('No workspace layout received')

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('editor',type=Path)
    parser.add_argument('fixture',type=Path)
    args=parser.parse_args()
    with socket.socket() as server:
        server.bind(('127.0.0.1',0))
        server.listen(1)
        server.settimeout(20)
        env=dict(os.environ,HORO_QUEST_PANEL_PORT=str(server.getsockname()[1]))
        process=subprocess.Popen([args.editor,'--renderer=opengl','--project',args.fixture],env=env)
        try:
            with server.accept()[0] as peer:
                exercise(peer)
        finally:
            def close(hwnd,_):
                pid=ctypes.c_ulong()
                ctypes.windll.user32.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
                if pid.value==process.pid and ctypes.windll.user32.IsWindowVisible(hwnd):
                    ctypes.windll.user32.PostMessageW(hwnd,16,0,0)
                return True
            callback=ctypes.WINFUNCTYPE(ctypes.c_bool,ctypes.c_void_p,ctypes.c_void_p)(close)
            ctypes.windll.user32.EnumWindows(callback,0)
            process.wait(timeout=10)

if __name__=='__main__':
    main()
