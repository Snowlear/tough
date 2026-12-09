"""play.py - a bundle to a testing track of Google Play, with a service account's key and nothing but Python.

  python tools/play.py tracks --package com.you.game
        the app's tracks and what is on each (nothing is changed)
  python tools/play.py upload --package com.you.game --aab build/android/game.aab --track NAME --dry
        Google takes the bundle and checks the release; then it is thrown away: nothing is published
  python tools/play.py upload --package com.you.game --aab build/android/game.aab --track NAME
        [--notes release-notes.txt] [--name "1.0.2 (7)"] [--status completed|draft] [--hold-review]
        the bundle is published to that track
  python tools/play.py listings --package com.you.game --file listing.txt [--dry] [--only cs-CZ,da-DK]
        the store page's words (title, short and full description), a language a block; only what differs
        from what Google Play has is sent. It needs the permission to manage the store presence.

The key is the .json file of a service account that the Play Console has let release to testing tracks:
--key FILE, else $TOUGH_PLAY_KEY, else ~/keys/play-service-account.json. It is read and used here and never
printed. Production is refused: a release to everyone is made in the Play Console, by a person.

--file for listings is a text file, a language a block:
    === en-US
    title: My Game
    short: What it is, in a line.

    The full description, as many lines as it takes.

--notes is a file as the Play Console takes it: <en-US> text </en-US> <tr-TR> text </tr-TR> ...
--status draft leaves the release in the Console for a person to send out (an app that has never been
published takes only drafts). --hold-review commits without sending the change for review.

docs/android.md says how the service account is made.
"""
import base64, hashlib, json, os, re, sys, time, urllib.error, urllib.parse, urllib.request

API = 'https://androidpublisher.googleapis.com/androidpublisher/v3/applications/'
UPLOAD = 'https://androidpublisher.googleapis.com/upload/androidpublisher/v3/applications/'
SCOPE = 'https://www.googleapis.com/auth/androidpublisher'


def fail(msg):
    sys.stderr.write(msg + '\n')
    sys.exit(1)


# ---------------------------------------------------------------- the key: an RSA signature, by hand

def der_read(b, at):
    """One DER element at b[at]: (tag, where its value starts, where it ends)."""
    tag, n, at = b[at], b[at + 1], at + 2
    if n & 0x80:
        k = n & 0x7F
        n = int.from_bytes(b[at:at + k], 'big')
        at += k
    return tag, at, at + n


def der_ints(b, start, end):
    """The whole numbers directly inside b[start:end]."""
    out, at = [], start
    while at < end:
        tag, s, e = der_read(b, at)
        if tag == 2:
            out.append(int.from_bytes(b[s:e], 'big'))
        at = e
    return out


def rsa_numbers(pem):
    """(n, d) of a private key in PEM: PKCS#8 ("BEGIN PRIVATE KEY") or PKCS#1 ("BEGIN RSA PRIVATE KEY")."""
    m = re.search(r'-----BEGIN (RSA )?PRIVATE KEY-----(.*?)-----END (RSA )?PRIVATE KEY-----', pem, re.S)
    if not m:
        fail('the key file holds no private key')
    b = base64.b64decode(''.join(m.group(2).split()))
    tag, s, e = der_read(b, 0)
    if not m.group(1):                                       # PKCS#8: version, algorithm, then the key inside an octet string
        at = s
        while at < e:
            tag, vs, ve = der_read(b, at)
            if tag == 4:
                tag, s, e = der_read(b, vs)
                break
            at = ve
        else:
            fail('the private key is not in a form this tool reads')
    nums = der_ints(b, s, e)                                 # version, n, e, d, p, q, ...
    if len(nums) < 4:
        fail('the private key is not an RSA key')
    return nums[1], nums[3]


def rsa_sign(pem, message):
    """RSASSA-PKCS1-v1_5 with SHA-256, as a JWT's RS256 asks."""
    n, d = rsa_numbers(pem)
    k = (n.bit_length() + 7) // 8
    t = bytes.fromhex('3031300d060960864801650304020105000420') + hashlib.sha256(message).digest()
    em = b'\x00\x01' + b'\xff' * (k - len(t) - 3) + b'\x00' + t
    return pow(int.from_bytes(em, 'big'), d, n).to_bytes(k, 'big')


def b64url(b):
    return base64.urlsafe_b64encode(b).rstrip(b'=')


def jwt(account, now):
    head = b64url(json.dumps({'alg': 'RS256', 'typ': 'JWT'}, separators=(',', ':')).encode())
    aud = account.get('token_uri', 'https://oauth2.googleapis.com/token')
    claim = b64url(json.dumps({'iss': account['client_email'], 'scope': SCOPE, 'aud': aud, 'iat': now, 'exp': now + 3000},
                              separators=(',', ':')).encode())
    return (head + b'.' + claim + b'.' + b64url(rsa_sign(account['private_key'], head + b'.' + claim))).decode()


# ---------------------------------------------------------------- the calls

def call(method, url, token=None, body=None, kind='application/json', form=None):
    data = body
    if form is not None:
        data, kind = urllib.parse.urlencode(form).encode(), 'application/x-www-form-urlencoded'
    elif isinstance(body, (dict, list)):
        data = json.dumps(body).encode()
    req = urllib.request.Request(url, data=data, method=method)
    if data is not None:
        req.add_header('Content-Type', kind)
    if token:
        req.add_header('Authorization', 'Bearer ' + token)
    try:
        with urllib.request.urlopen(req, timeout=300) as r:
            raw = r.read()
    except urllib.error.HTTPError as e:
        text = e.read().decode('utf-8', 'replace')
        try:
            text = json.loads(text)['error']['message']
        except Exception:
            pass
        hint = ''
        if 'draft' in text.lower():
            hint = '\n(an app that has never been published takes only drafts: add --status draft, and send the release out in the Play Console)'
        if 'changesNotSentForReview' in text:
            hint = '\n(add --hold-review)'
        if 'already been used' in text:
            hint = '\n(a build with this number is on Google Play already: make a new build, its number one higher)'
        elif e.code in (401, 403) and not hint:
            hint = '\n(the service account is not let do this: Play Console, Users and permissions, its rights for this app; new rights can take a while to work)'
        fail('Google Play said no (%d): %s%s' % (e.code, text, hint))
    except urllib.error.URLError as e:
        fail('Google Play could not be reached: %s' % e.reason)
    return json.loads(raw) if raw else {}


def read_account(path):
    path = path or os.environ.get('TOUGH_PLAY_KEY') or os.path.join(os.path.expanduser('~'), 'keys', 'play-service-account.json')
    if not os.path.isfile(path):
        fail('no service account key at %s (--key FILE, or $TOUGH_PLAY_KEY); docs/android.md says how to make one' % path)
    with open(path, encoding='utf-8') as f:
        account = json.load(f)
    if 'client_email' not in account or 'private_key' not in account:
        fail('%s is not a service account key' % path)
    return account


def sign_in(account):
    aud = account.get('token_uri', 'https://oauth2.googleapis.com/token')
    r = call('POST', aud, form={'grant_type': 'urn:ietf:params:oauth:grant-type:jwt-bearer', 'assertion': jwt(account, int(time.time()))})
    return r['access_token']


def read_notes(path):
    with open(path, encoding='utf-8') as f:
        text = f.read()
    notes = [{'language': m.group(1), 'text': m.group(2).strip()} for m in re.finditer(r'<([A-Za-z0-9-]+)>(.*?)</\1>', text, re.S)]
    if not notes:
        fail('%s holds no notes (<en-US> text </en-US> ...)' % path)
    for n in notes:
        if len(n['text']) > 500:
            fail('the %s note is %d characters long: Google Play takes 500' % (n['language'], len(n['text'])))
    return notes


def read_listings(path):
    with open(path, encoding='utf-8') as f:
        text = f.read().replace('\r\n', '\n')
    pages = {}
    for block in text.split('\n=== ')[1:]:
        head, _, full = block.partition('\n\n')
        lines = head.split('\n')
        title = [l[6:].strip() for l in lines if l.startswith('title:')]
        short = [l[6:].strip() for l in lines if l.startswith('short:')]
        code = lines[0].strip()
        if not title or not short or not full.strip():
            fail('%s: the %s block lacks a title, a short line or a description' % (path, code))
        if len(title[0]) > 30 or len(short[0]) > 80 or len(full.strip()) > 4000:
            fail('%s: too long (title 30, short 80, full 4000 characters at most)' % code)
        pages[code] = {'language': code, 'title': title[0], 'shortDescription': short[0], 'fullDescription': full.strip()}
    if not pages:
        fail('%s holds no pages ("=== en-US", "title:", "short:", an empty line, the description)' % path)
    return pages


def listings(args, package, base):
    pages = read_listings(arg(args, '--file') or fail('--file listing.txt is needed'))
    only = arg(args, '--only')
    if only:
        pages = {k: v for k, v in pages.items() if k in only.split(',')}
    dry = '--dry' in args
    token = sign_in(read_account(arg(args, '--key')))
    edit = call('POST', base, token, body={})['id']
    have = {l['language']: l for l in call('GET', '%s/%s/listings' % (base, edit), token).get('listings', [])}
    sent = 0
    print('%s: the store page in %d languages%s' % (package, len(pages), ', a dry run' if dry else ''))
    for code, page in pages.items():
        old = have.get(code)
        same = old and all((old.get(k) or '').replace('\r\n', '\n').strip() == page[k] for k in ('title', 'shortDescription', 'fullDescription'))
        if same:
            continue
        call('PUT', '%s/%s/listings/%s' % (base, edit, urllib.parse.quote(code, safe='')), token, body=page)
        print('  %-7s %s' % (code, 'changed' if old else 'new'))
        sent += 1
    if not sent:
        call('DELETE', '%s/%s' % (base, edit), token)
        print('  Google Play has all of it already: nothing to send')
        return
    if dry:
        call('POST', '%s/%s:validate' % (base, edit), token)
        call('DELETE', '%s/%s' % (base, edit), token)
        print('  Google Play accepts them. Nothing was changed (a dry run).')
        return
    call('POST', '%s/%s:commit%s' % (base, edit, '?changesNotSentForReview=true' if '--hold-review' in args else ''), token)
    print('  sent: %d pages changed' % sent)


def show_tracks(tracks):
    for t in tracks:
        rel = t.get('releases') or []
        if not rel:
            print('  %-24s (empty)' % t.get('track'))
        for r in rel:
            print('  %-24s %-10s %-16s builds %s' % (t.get('track'), r.get('status', ''), r.get('name', ''), ', '.join(r.get('versionCodes') or []) or '-'))


def arg(args, name, default=None):
    if name in args:
        i = args.index(name)
        if i + 1 >= len(args):
            fail('%s needs a value' % name)
        return args[i + 1]
    return default


def main(args):
    if not args or args[0] not in ('tracks', 'upload', 'listings'):
        fail(__doc__)
    package = arg(args, '--package') or fail('--package com.you.game is needed')
    base = API + package + '/edits'
    if args[0] == 'listings':
        listings(args, package, base)
        return
    if args[0] == 'tracks':
        token = sign_in(read_account(arg(args, '--key')))
        edit = call('POST', base, token, body={})['id']
        tracks = call('GET', '%s/%s/tracks' % (base, edit), token).get('tracks', [])
        call('DELETE', '%s/%s' % (base, edit), token)
        print('%s: its tracks' % package)
        show_tracks(tracks)
        return
    aab, track = arg(args, '--aab'), arg(args, '--track')
    if not aab or not os.path.isfile(aab):
        fail('--aab FILE is needed, and the file must be there')
    if not track:
        fail('--track NAME is needed ("tracks" lists the app\'s)')
    if track.split(':')[-1] == 'production':
        fail('production is not for this tool: a release to everyone is made in the Play Console')
    status = arg(args, '--status', 'completed')
    if status not in ('completed', 'draft'):
        fail('--status is completed or draft')
    notes = read_notes(arg(args, '--notes')) if arg(args, '--notes') else []
    dry = '--dry' in args
    with open(aab, 'rb') as f:
        data = f.read()
    token = sign_in(read_account(arg(args, '--key')))
    edit = call('POST', base, token, body={})['id']
    print('%s: %s (%d bytes) to the track "%s"%s' % (package, os.path.basename(aab), len(data), track, ', a dry run' if dry else ''))
    up = call('POST', '%s%s/edits/%s/bundles?uploadType=media' % (UPLOAD, package, edit), token, body=data, kind='application/octet-stream')
    code = up['versionCode']
    print('  the bundle is in: build %s' % code)
    release = {'versionCodes': [str(code)], 'status': status}
    if arg(args, '--name'):
        release['name'] = arg(args, '--name')
    if notes:
        release['releaseNotes'] = notes
    call('PUT', '%s/%s/tracks/%s' % (base, edit, urllib.parse.quote(track, safe='')), token, body={'track': track, 'releases': [release]})
    print('  the release is set: %s, notes in %d languages' % (status, len(notes)))
    if dry:
        call('POST', '%s/%s:validate' % (base, edit), token)
        call('DELETE', '%s/%s' % (base, edit), token)
        print('  Google Play accepts it. Nothing was published (a dry run).')
        return
    call('POST', '%s/%s:commit%s' % (base, edit, '?changesNotSentForReview=true' if '--hold-review' in args else ''), token)
    print('  published: build %s is %s on "%s"' % (code, 'a draft' if status == 'draft' else 'out', track))


if __name__ == '__main__':
    main(sys.argv[1:])
