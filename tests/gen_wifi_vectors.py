"""Independent WPA2 reference vectors, using stdlib SHA1 and cryptography AES."""
import hashlib,hmac
from cryptography.hazmat.primitives.keywrap import aes_key_wrap
from cryptography.hazmat.primitives.ciphers.aead import AESCCM
import sys
mac=bytes.fromhex('021122334455')
ap=bytes.fromhex('02aabbccddee')
src=bytes.fromhex('020101010101')
ssid=b'rtos-test'
pmk=hashlib.pbkdf2_hmac('sha1',b'testpassword',ssid,4096,32)
sn=bytes(range(32))
an=bytes(range(32,64))
rsn=bytes.fromhex('30140100000fac040100000fac040100000fac020000')
gtk=bytes(range(128,144))
ptk=b''.join(hmac.digest(pmk,b'Pairwise key expansion\0'+min(mac,ap)+max(mac,ap)+min(sn,an)+max(sn,an)+bytes([i]),'sha1') for i in range(3))[:48]
def eapol(info,replay,nonce=b'',keydata=b'',signed=False):
    e=bytearray(99+len(keydata));e[0:2]=b'\x02\x03';e[2:4]=(len(e)-4).to_bytes(2,'big');e[4]=2
    e[5:7]=info.to_bytes(2,'big');e[7:9]=(16 if info&0x80 else 0).to_bytes(2,'big');e[9:17]=replay.to_bytes(8,'big')
    e[17:17+len(nonce)]=nonce;e[97:99]=len(keydata).to_bytes(2,'big');e[99:]=keydata
    if signed:e[81:97]=hmac.digest(ptk[:16],e,'sha1')[:16]
    return bytes(e)
snap=bytes.fromhex('aaaa03000000')
def from_ap(e,seq=0):
    return b'\x08\x02\0\0'+mac+ap+ap+(seq<<4).to_bytes(2,'little')+snap+b'\x88\x8e'+e
kde=bytes.fromhex('dd16000fac010100')+gtk
kd=rsn+kde;kd+=b'\xdd'+bytes((-len(kd)-1)%8)
m1=from_ap(eapol(0x008a,1,an))
m3=from_ap(eapol(0x13ca,2,an,aes_key_wrap(ptk[16:32],kd),True),1)
m2=eapol(0x010a,1,sn,rsn,True)
m4=eapol(0x030a,2,signed=True)
arp=snap+b'\x08\x06'+bytes(range(28))
def encrypted(dest,source,gtk_id,key,pn=3):
    hdr=b'\x08\x42\0\0'+dest+ap+source+b'\x90\0'
    aad=bytes([hdr[0]&0x8f,hdr[1]&0xc7])+hdr[4:22]+bytes([hdr[22]&15,0])
    nonce=b'\0'+ap+pn.to_bytes(6,'big')
    p=pn.to_bytes(6,'little')
    cc=p[:2]+b'\0'+bytes([0x20|(gtk_id<<6)])+p[2:]
    return hdr+cc+AESCCM(key,tag_length=8).encrypt(nonce,arp,aad)
data=encrypted(mac,src,0,ptk[32:])
txhdr=b'\x08\x41\0\0'+ap+mac+b'\xff'*6+b'\x40\0'
txaad=bytes([txhdr[0]&0x8f,txhdr[1]&0xc7])+txhdr[4:22]+bytes([txhdr[22]&15,0])
txcc=bytes.fromhex('0100002000000000')
tx=txhdr+txcc+AESCCM(ptk[32:],tag_length=8).encrypt(b'\0'+mac+(1).to_bytes(6,'big'),snap+b'\x08\x06'+bytes(28),txaad)
group=encrypted(b'\xff'*6,src,1,gtk)
def arr(n,b):return 'static const unsigned char '+n+'[]={'+','.join('0x%02x'%x for x in b)+'};\n'
with open(sys.argv[1],'w') as f:
    for n,b in [('v_pmk',pmk),('v_ptk',ptk),('v_m1',m1),('v_m3',m3),('v_m2',m2),('v_m4',m4),('v_data',data),('v_tx',tx),('v_group',group),('v_rsn',rsn),('v_gtk',gtk)]:f.write(arr(n,b))
