"""Windows user credentials and conditional WebDAV transfers for save sync."""
import base64
import ctypes
from ctypes import wintypes
import http.client
import re
import ssl
from urllib.parse import quote, unquote, urlsplit
import uuid


class SyncError(ValueError):
    pass


class Offline(SyncError):
    pass


class Conflict(SyncError):
    pass


class CompatibilityRequired(SyncError):
    """Only a capability check may request approval for weaker concurrency."""


def protect(value, decrypt=False):
    """DPAPI user scope. The clear text never goes into library.json."""
    if not value:
        return ''
    class Blob(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('data', ctypes.c_void_p)]
    data = base64.b64decode(value, validate=True) if decrypt else value.encode('utf-8')
    raw = ctypes.create_string_buffer(data)
    source = Blob(len(data), ctypes.addressof(raw))
    output = Blob()
    api = ctypes.windll.crypt32
    func = api.CryptUnprotectData if decrypt else api.CryptProtectData
    if not func(ctypes.byref(source), None, None, None, None, 1, ctypes.byref(output)):
        raise SyncError('Cannot access WebDAV credentials. Re-enter the password for this Windows user.')
    try:
        result = ctypes.string_at(output.data, output.size)
        return result.decode('utf-8') if decrypt else base64.b64encode(result).decode('ascii')
    finally:
        ctypes.memset(output.data, 0, output.size)
        ctypes.windll.kernel32.LocalFree(ctypes.c_void_p(output.data))


def components(path):
    for part in path.strip('/').split('/'):
        if part in ('.', '..') or '\\' in part or any(ord(c) < 32 for c in part):
            raise SyncError('Invalid WebDAV folder.')
        if part:
            yield quote(part, safe='')


class WebDAV:
    def __init__(self, config, timeout=5):
        self.allow_compatibility = config.get('allow_compatibility') is True
        self.compatibility = False
        self.url = urlsplit(config['url'].strip())
        url = self.url
        if not url.hostname or url.username is not None or url.query or url.fragment:
            raise SyncError('Use a WebDAV base URL without credentials, query or fragment.')
        if url.scheme not in ('http', 'https'):
            raise SyncError('Use an HTTP or HTTPS URL for WebDAV.')
        self.timeout = timeout
        self.base = '/'.join(components(unquote(url.path)))
        user = config.get('user', '')
        profile = config.get('profile', 'default')
        if ':' in user or '/' in profile or not profile.strip() or not profile.isprintable():
            raise SyncError('Invalid WebDAV username or save profile.')
        self.folder = '/'.join(components(config.get('folder', 'PeanutsNative/saves') + '/v1/' + profile))
        self.headers = {'Accept-Encoding': 'identity', 'Cache-Control': 'no-cache'}
        if user:
            password = protect(config.get('secret', ''), decrypt=True)
            token = base64.b64encode(f'{user}:{password}'.encode()).decode('ascii')
            self.headers['Authorization'] = 'Basic ' + token
        self.context = ssl.create_default_context() if url.scheme == 'https' else None

    def request(self, method, path, body=None, headers=None, allowed=(200,), limit=65536):
        # No automatic redirects, proxies or credentials in URLs and errors.
        cls = http.client.HTTPSConnection if self.context else http.client.HTTPConnection
        conn = cls(self.url.hostname, self.url.port, timeout=self.timeout,
                   **({'context': self.context} if self.context else {}))
        try:
            target = '/' + '/'.join(filter(None, (self.base, path)))
            conn.request(method, target, body, {**self.headers, **(headers or {})})
            response = conn.getresponse()
            if response.status not in allowed:
                if response.status == 412:
                    raise Conflict('Another device changed the remote save. Sync again.')
                if response.status >= 500 or response.status in (408, 429):
                    raise Offline(f'Server unavailable (HTTP {response.status}).')
                raise SyncError(f'WebDAV {method} failed (HTTP {response.status}). Check access and path.')
            data = response.read(limit + 1)
            if len(data) > limit:
                raise SyncError('WebDAV response exceeds the size limit.')
            return response.status, response.getheader('ETag'), data
        except ssl.SSLError:
            raise SyncError('TLS verification failed. Check the WebDAV certificate.') from None
        except (OSError, http.client.HTTPException):
            raise Offline('WebDAV unreachable or transfer interrupted.') from None
        finally:
            conn.close()

    def mkdirs(self, path):
        parts = path.split('/')
        for i in range(1, len(parts) + 1):
            self.request('MKCOL', '/'.join(parts[:i]) + '/', allowed=(201, 405))

    def put(self, path, data, etag=None, *, plain=False, probing=False):
        condition = {} if plain else {'If-Match': etag} if etag else {'If-None-Match': '*'}
        kind = 'application/json' if path.endswith('.json') else 'application/octet-stream'
        allowed = (200, 201, 204, 400, 501) if probing else (200, 201, 204)
        return self.request('PUT', path, data, {**condition, 'Content-Type': kind}, allowed)[0]

    def require_compatibility(self, reason):
        if not self.allow_compatibility:
            raise CompatibilityRequired(reason)
        self.compatibility = True

    def _strict_probe(self, path, tag):
        if not strong(tag):
            return 'The server does not provide strong ETags.'
        for condition, name in ((None, 'If-None-Match'), ('"invalid-' + uuid.uuid4().hex + '"', 'If-Match')):
            try:
                self.put(path, b'{"test":1}', condition, probing=True)
            except Conflict:
                continue
            return f'The server does not enforce {name}.'
        try:
            status = self.put(path, b'{"test":2}', tag, probing=True)
        except Conflict:
            return 'The server rejected the current ETag on the test file.'
        if status in (400, 501):
            return 'The server rejects conditional updates.'
        _, updated, body = self.request('GET', path)
        if body != b'{"test":2}':
            raise SyncError('Server returned incorrect probe content.')
        if not strong(updated) or updated == tag:
            return 'The server does not update ETags reliably.'

    def probe(self):
        """Verify both conditional operations on an isolated file, never on a save."""
        self.mkdirs(self.folder)
        path = self.folder + '/probe-' + uuid.uuid4().hex + '.json'
        self.compatibility = False
        status = self.put(path, b'{}', probing=True)
        if status in (400, 501):
            self.put(path, b'{}', plain=True)
        try:
            _, tag, data = self.request('GET', path)
            if data != b'{}':
                raise SyncError('Server returned incorrect probe content.')
            reason = ('The server rejects conditional file creation.' if status in (400, 501)
                      else self._strict_probe(path, tag))
            if reason:
                self.put(path, b'{"test":3}', plain=True)
                if self.request('GET', path)[2] != b'{"test":3}':
                    raise SyncError('Server could not verify a regular update.')
                self.require_compatibility(reason)
        finally:
            self.request('DELETE', path, allowed=(200, 204, 404))
        return ('Compatibility mode verified. Sync one device at a time.' if self.compatibility
                else 'Strict mode verified. Conditional writes supported.')


def strong(etag):
    return bool(etag and re.fullmatch(r'"[!#-~]*"', etag))
