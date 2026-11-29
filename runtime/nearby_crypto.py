"""Keys for Nearby (docs/NEARBY_PLAN.md): Ed25519 signatures and X25519 key agreement through the OpenSSL EVP API
that is already in the image, so the work runs in C and no cryptography is written here. HMAC-SHA256 from the
standard library covers the rest (rotating ids and sealing a friend's presence).

Everything returns None or False on a failure instead of raising, so a peer's bad bytes never end the helper.
"""
import ctypes as c
import ctypes.util
import hashlib
import hmac
import os
import sys

_lib = None


def _crypto():
    global _lib
    if _lib is not None: return _lib or None
    if sys.platform == 'darwin':
        # Development hosts only: Apple's /usr/lib/libcrypto.dylib aborts the process that loads it.
        name = next(
            (
                p for p in
                ('/opt/homebrew/opt/openssl@3/lib/libcrypto.dylib', '/usr/local/opt/openssl@3/lib/libcrypto.dylib')
                if os.path.exists(p)
            ), None
        )
    else:
        name = ctypes.util.find_library('crypto') or 'libcrypto.so.3'
    try:
        lib = c.CDLL(name) if name else None
    except OSError:
        lib = None
    if lib is None:
        _lib = False
        return None

    def api(fname, restype, args):
        f = getattr(lib, fname)
        f.restype = restype
        f.argtypes = args
        return f

    lib.new_private = api(
        'EVP_PKEY_new_raw_private_key_ex', c.c_void_p, [c.c_void_p, c.c_char_p, c.c_char_p, c.c_char_p, c.c_size_t]
    )
    lib.new_public = api(
        'EVP_PKEY_new_raw_public_key_ex', c.c_void_p, [c.c_void_p, c.c_char_p, c.c_char_p, c.c_char_p, c.c_size_t]
    )
    lib.get_public = api('EVP_PKEY_get_raw_public_key', c.c_int, [c.c_void_p, c.c_char_p, c.POINTER(c.c_size_t)])
    lib.free_key = api('EVP_PKEY_free', None, [c.c_void_p])
    lib.md_new = api('EVP_MD_CTX_new', c.c_void_p, [])
    lib.md_free = api('EVP_MD_CTX_free', None, [c.c_void_p])
    lib.sign_init = api('EVP_DigestSignInit', c.c_int, [c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p])
    lib.sign = api(
        'EVP_DigestSign', c.c_int, [c.c_void_p, c.c_char_p, c.POINTER(c.c_size_t), c.c_char_p, c.c_size_t]
    )
    lib.verify_init = api(
        'EVP_DigestVerifyInit', c.c_int, [c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p]
    )
    lib.verify = api('EVP_DigestVerify', c.c_int, [c.c_void_p, c.c_char_p, c.c_size_t, c.c_char_p, c.c_size_t])
    lib.ctx_new = api('EVP_PKEY_CTX_new', c.c_void_p, [c.c_void_p, c.c_void_p])
    lib.ctx_free = api('EVP_PKEY_CTX_free', None, [c.c_void_p])
    lib.derive_init = api('EVP_PKEY_derive_init', c.c_int, [c.c_void_p])
    lib.derive_peer = api('EVP_PKEY_derive_set_peer', c.c_int, [c.c_void_p, c.c_void_p])
    lib.derive = api('EVP_PKEY_derive', c.c_int, [c.c_void_p, c.c_char_p, c.POINTER(c.c_size_t)])
    _lib = lib
    return lib


def available():
    return _crypto() is not None


def _private(kind, secret):
    lib = _crypto()
    if lib is None or len(secret) != 32: return None
    return lib.new_private(None, kind, None, secret, 32) or None


def _public_key(kind, public):
    lib = _crypto()
    if lib is None or len(public) != 32: return None
    return lib.new_public(None, kind, None, public, 32) or None


def _raw_public(kind, secret):
    lib = _crypto()
    key = _private(kind, secret)
    if not key: return None
    try:
        out = c.create_string_buffer(32)
        size = c.c_size_t(32)
        return out.raw[:32] if lib.get_public(key, out, c.byref(size)) == 1 and size.value == 32 else None
    finally:
        lib.free_key(key)


# -- Ed25519 ---------------------------------------------------------------------------------------------------
def new_secret():
    return os.urandom(32)


def sign_public(secret):
    """The Ed25519 public key of a 32-byte secret."""
    return _raw_public(b'ED25519', secret)


def sign(secret, message):
    lib = _crypto()
    key = _private(b'ED25519', secret)
    if not key: return None
    ctx = lib.md_new()
    try:
        out = c.create_string_buffer(64)
        size = c.c_size_t(64)
        if ctx and lib.sign_init(ctx, None, None, None, key) == 1 and lib.sign(
            ctx, out, c.byref(size), message, len(message)
        ) == 1 and size.value == 64:
            return out.raw[:64]
        return None
    finally:
        if ctx: lib.md_free(ctx)
        lib.free_key(key)


def verify(public, signature, message):
    if len(signature) != 64: return False
    lib = _crypto()
    key = _public_key(b'ED25519', public)
    if not key: return False
    ctx = lib.md_new()
    try:
        return bool(
            ctx and lib.verify_init(ctx, None, None, None, key) == 1
            and lib.verify(ctx, signature, 64, message, len(message)) == 1
        )
    finally:
        if ctx: lib.md_free(ctx)
        lib.free_key(key)


# -- X25519 ----------------------------------------------------------------------------------------------------
def agree_public(secret):
    return _raw_public(b'X25519', secret)


def agree(secret, peer_public):
    """The 32-byte X25519 shared secret, or None (a peer key that gives all zeros is refused by OpenSSL)."""
    lib = _crypto()
    mine = _private(b'X25519', secret)
    theirs = _public_key(b'X25519', peer_public)
    ctx = lib.ctx_new(mine, None) if mine and theirs else None
    try:
        if not ctx or lib.derive_init(ctx) != 1 or lib.derive_peer(ctx, theirs) != 1: return None
        out = c.create_string_buffer(32)
        size = c.c_size_t(32)
        if lib.derive(ctx, out, c.byref(size)) != 1 or size.value != 32: return None
        shared = out.raw[:32]
        return None if shared == b'\0' * 32 else shared
    finally:
        if ctx: lib.ctx_free(ctx)
        if mine: lib.free_key(mine)
        if theirs: lib.free_key(theirs)


# -- HMAC-SHA256 -----------------------------------------------------------------------------------------------
def mac(key, *parts):
    h = hmac.new(key, digestmod=hashlib.sha256)
    for part in parts:
        h.update(len(part).to_bytes(2, 'big'))
        h.update(part)
    return h.digest()


def seal(key, nonce, plain):
    """Encrypt-then-MAC with two keys derived from `key`: an HMAC-SHA256 keystream (a PRF in counter mode) and a
    16-byte tag over the nonce and the cipher text. For short presence records, never more than a few hundred
    bytes."""
    if len(plain) > 4096: return None
    stream_key, tag_key = mac(key, b'stream'), mac(key, b'tag')
    stream = b''.join(mac(stream_key, nonce, i.to_bytes(4, 'big')) for i in range((len(plain) + 31) // 32))
    body = bytes(a ^ b for a, b in zip(plain, stream))
    return body + mac(tag_key, nonce, body)[:16]


def unseal(key, nonce, sealed):
    if len(sealed) < 16 or len(sealed) > 4096 + 16: return None
    body, tag = sealed[:-16], sealed[-16:]
    stream_key, tag_key = mac(key, b'stream'), mac(key, b'tag')
    if not hmac.compare_digest(mac(tag_key, nonce, body)[:16], tag): return None
    stream = b''.join(mac(stream_key, nonce, i.to_bytes(4, 'big')) for i in range((len(body) + 31) // 32))
    return bytes(a ^ b for a, b in zip(body, stream))
