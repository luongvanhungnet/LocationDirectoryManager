"""TLS integration test. Requires a migrated, disposable PostgreSQL database.
DATABASE_URL=... python3 tests/integration/test_flow.py
Starts and stops its own server; never deletes pre-existing data.
"""
import json
import os
import pathlib
import socket
import ssl
import struct
import subprocess
import tempfile
import time
import unittest
import uuid
import shlex

ROOT = pathlib.Path(__file__).resolve().parents[2]

class Peer:
    def __init__(self, port, cert):
        ctx = ssl.create_default_context(cafile=str(cert))
        ctx.minimum_version = ssl.TLSVersion.TLSv1_3
        self.s = ctx.wrap_socket(socket.create_connection(('localhost', port), timeout=10), server_hostname='localhost')
        self.token = ''
        self.seq = 0

    def read(self, size):
        result = b''
        while len(result) < size:
            part = self.s.recv(size - len(result))
            if not part:
                raise EOFError('server disconnected')
            result += part
        return result

    def call(self, op, data=None, ok=True, fragmented=False):
        self.seq += 1
        payload = json.dumps(dict(id=self.seq, op=op, token=self.token, data=data or {})).encode()
        frame = struct.pack('!I', len(payload)) + payload
        if fragmented:
            for i in range(0, len(frame), 3):
                self.s.sendall(frame[i:i+3])
        else:
            self.s.sendall(frame)
        reply = json.loads(self.read(struct.unpack('!I', self.read(4))[0]))
        assert reply['id'] == self.seq, reply
        assert reply['ok'] == ok, reply
        return reply.get('data')

class Flow(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not os.environ.get('DATABASE_URL'):
            raise unittest.SkipTest('Set DATABASE_URL to a disposable migrated database')
        cls.tmp = tempfile.TemporaryDirectory()
        cert = pathlib.Path(cls.tmp.name) / 'cert.pem'
        cls.cert = cert
        key = pathlib.Path(cls.tmp.name) / 'key.pem'
        subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1','-keyout',str(key),'-out',str(cert),'-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost'],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        with socket.socket() as probe:
            probe.bind(('127.0.0.1',0))
            cls.port = probe.getsockname()[1]
        command = shlex.split(os.environ.get('LDM_SERVER_WRAPPER','')) + [str(ROOT/os.environ.get('LDM_BUILD_DIR','build')/'server/ldm-server')]
        cls.server = subprocess.Popen(command, env={**os.environ,'PORT':str(cls.port),'TLS_CERT':str(cert),'TLS_KEY':str(key)})
        cls.peers = []
        for attempt in range(100):
            try:
                cls.a = Peer(cls.port, cert)
                break
            except OSError:
                time.sleep(.05)
        else:
            cls.server.terminate()
            raise RuntimeError('server did not start')
        cls.b = Peer(cls.port, cert)
        cls.peers = [cls.a, cls.b]

    @classmethod
    def tearDownClass(cls):
        for peer in cls.peers:
            peer.s.close()
        cls.server.terminate()
        code = cls.server.wait(timeout=15)
        cls.tmp.cleanup()
        assert code == 0, f'Server exit status: {code}'

    def test_account_places_sharing_backup_conflict(self):
        a,b=self.a,self.b
        suffix=uuid.uuid4().hex[:12]
        ua,ub='alice_'+suffix,'bob_'+suffix
        password='secure_password_123'
        for peer,name in [(a,ua),(b,ub)]:
            peer.call('register',dict(username=name,password=password,display_name=name),fragmented=True)
            peer.call('login',dict(username=name,password='wrong'),ok=False)
            login=peer.call('login',dict(username=name,password=password))
            peer.token=login['token']
        a.call('register',dict(username=ua,password=password),ok=False)
        a.call('profile',dict(display_name='Alice'))
        self.assertEqual(a.call('users.search',dict(query=ub))[0]['username'],ub)
        place=dict(id='p1',name='Cà phê Hà Nội',category='Cà phê',address='Hà Nội',notes='Yên tĩnh',tags='weekend',favorite=True,revision=0)
        synced=a.call('sync',dict(changes=[place]))
        self.assertEqual(synced['places'][0]['revision'],1)
        self.assertEqual(a.call('sync',dict(changes=[place]))['conflicts'],['p1'])
        b.call('share',dict(place_id='p1',username=ua),ok=False)
        a.call('share',dict(place_id='p1',username=ub))
        b.call('logout')
        login=b.call('login',dict(username=ub,password=password))
        b.token=login['token']
        self.assertEqual(login['pending_shares'],1)
        notice=b.call('notifications')[0]
        self.assertEqual(notice['sender'],ua)
        b.call('share.respond',dict(id=notice['id'],accept=True))
        b.call('share.respond',dict(id=notice['id'],accept=True),ok=False)
        shared=b.call('sync')['places'][0]
        self.assertEqual(shared['shared_by'],ua)
        self.assertNotEqual(shared['id'],place['id'])
        backup=a.call('backup.create')['id']
        self.assertEqual(a.call('backup.list')[0]['count'],1)
        b.call('backup.restore',dict(id=backup),ok=False)
        place.update(revision=1,deleted=True)
        a.call('sync',dict(changes=[place]))
        a.call('backup.restore',dict(id=backup))
        restored=a.call('sync')['places'][0]
        self.assertFalse(restored['deleted'])
        self.assertGreater(restored['revision'],2)
        a.call('share',dict(place_id='p1',username=ub))
        n=b.call('notifications')[0]
        b.call('share.respond',dict(id=n['id'],accept=False))
        self.assertEqual(b.call('notifications'),[])
        a.call('logout')
        a.call('sync',ok=False)

    def test_qt_backend(self):
        executable=ROOT/os.environ.get('LDM_BUILD_DIR','build')/'client/client_tests'
        if not executable.exists():
            self.skipTest('Client not built')
        subprocess.run([str(executable),'onlineFlow'],check=True,timeout=90,
                       env={**os.environ,'LDM_TEST_PORT':str(self.port),'LDM_TEST_CERT':str(self.cert)})

    def test_concurrent_tls_clients(self):
        if os.environ.get('LDM_SKIP_LOAD'):
            self.skipTest('Load test disabled for memory instrumentation')
        suffix=uuid.uuid4().hex[:12]
        name='load_'+suffix
        password='load_test_password_123'
        self.a.call('register',dict(username=name,password=password))
        executable=ROOT/os.environ.get('LDM_BUILD_DIR','build')/'server/ldm-load'
        subprocess.run([str(executable),'localhost',str(self.port),str(self.cert),name,'100','3'],
                       check=True,timeout=120,env={**os.environ,'LDM_LOAD_PASSWORD':password})

if __name__ == '__main__':
    unittest.main(verbosity=2)
