import socket, base64, os, struct, json, time, urllib.request, threading, sys

HOST='127.0.0.1'; PORT=18767; TOKEN='gate0token'
s=socket.create_connection((HOST,PORT),timeout=5)
key=base64.b64encode(os.urandom(16)).decode()
req=(f"GET /events?token={TOKEN} HTTP/1.1\r\nHost: {HOST}:{PORT}\r\n"
     f"Upgrade: websocket\r\nConnection: Upgrade\r\n"
     f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n")
s.sendall(req.encode())
resp=b''
while b'\r\n\r\n' not in resp:
    resp+=s.recv(4096)
print(resp.split(b'\r\n')[0].decode(errors='replace'))
s.settimeout(0.5)

def recv_exact(n):
    b=b''
    while len(b)<n:
        c=s.recv(n-len(b))
        if not c: raise EOFError
        b+=c
    return b

events=[]
def reader():
    end=time.time()+14
    buf=b''
    while time.time()<end:
        try:
            h=recv_exact(2)
            op=h[0]&0xf; ln=h[1]&0x7f
            if ln==126: ln=struct.unpack('>H',recv_exact(2))[0]
            elif ln==127: ln=struct.unpack('>Q',recv_exact(8))[0]
            payload=recv_exact(ln)
            if op==1:
                events.append(payload.decode(errors='replace'))
            elif op==8:
                break
        except socket.timeout:
            continue
        except Exception:
            break

def post(data):
    body=urllib.parse.urlencode(data).encode()
    r=urllib.request.urlopen('http://127.0.0.1:18767/call',body,timeout=5)
    return r.read().decode()

import urllib.parse
t=threading.Thread(target=reader); t.start()
time.sleep(0.5)
vid=post({'method':'create','token':TOKEN})
print('view',vid)
post({'method':'load','id':vid,'token':TOKEN,'arg1':'https://www.whatismybrowser.com/'})
t.join()
for e in events:
    try:
        o=json.loads(e)
        if o.get('id')==int(vid) or o.get('event') in ('Created','Destroyed'):
            print(o.get('event'), 'id=',o.get('id'), 'value=',str(o.get('value'))[:60])
    except Exception:
        pass
post({'method':'destroy','id':vid,'token':TOKEN})
