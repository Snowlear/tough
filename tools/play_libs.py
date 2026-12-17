"""Pin Google's libraries, and everything they need, for build_android.sh.

Three things on Google Play go only through Google's own libraries: payments (Play Billing), AdMob's ads, with
the consent form Europe's law asks for before them (the User Messaging Platform), and Play Games (saves in the
cloud, achievements: Play Games Services). The engine uses them the way it uses Direct3D: as the one door, and
only in a game that sells something, shows ads or has Play Games. This tool is run by hand, when a library is to
be moved to a newer version (Google Play asks for a newer Billing every year or so):

    python tools/play_libs.py                        # the versions below
    python tools/play_libs.py billing=9.2.0 ads=25.6.0 consent=4.1.0 games=21.1.0   # then write them below too

A game has the store, ads, both, or none, and Play Games or not, so there are seven sets: billing, ads, both,
games, billing-games, ads-games, both-games. For each the tool works out what
the libraries depend on (Gradle's way: each module's .module file when it has one, its .pom otherwise; the
highest version asked for wins, and a module's constraints line its family up), downloads the files into the
cache build_android.sh uses, and writes three files the build reads, to be looked over and committed:
    engine/android/SET.lock   every file: its SHA-256, where it comes from, its package (for its R class)
    engine/android/SET.xml    what the libraries add to the manifest (permissions, activities, services)
    engine/android/SET.pro    the libraries' own rules for the shrinker (R8)
The build downloads only what the lock names, and only a file whose SHA-256 matches.

AdMob can let other ad networks bid for each ad (mediation): for that the package needs the network's AdMob
adapter and the network's own SDK, nothing in the game's code. Each network has its own three files, in
engine/android/ads/NAME.lock, .xml and .pro, with only what the ads set does not have already; build_android.sh
--ad-sources applovin,unity,... adds them to the set the game uses:

    python tools/play_libs.py sources                # every network, at the newest adapter for our ads version
    python tools/play_libs.py sources applovin=13.3.1.0   # an adapter at a version of one's own

The networks are worked out together, against every set that has ads, so that any of them with any set holds one
version of each library: when a network needs a newer version of something the set has already (Kotlin's
standard library, an AndroidX library), its lock carries that version, and the build takes it in place of the
set's, as Gradle would (the highest version asked for wins). A network's SDK
may carry native code (lib*.so): it goes into the package for the CPUs the game is built for, and the tool
checks that every 64-bit one is laid out for 16 KB pages, as Google Play asks.
"""
import hashlib, io, json, os, re, struct, sys, urllib.request, zipfile
import xml.etree.ElementTree as ET

VERSIONS = {"billing": "9.1.0", "ads": "25.5.0", "consent": "4.0.0", "games": "21.0.0"}
LIBS = {"billing": ("com.android.billingclient", "billing"),
        "ads": ("com.google.android.gms", "play-services-ads"),
        "consent": ("com.google.android.ump", "user-messaging-platform"),
        "games": ("com.google.android.gms", "play-services-games-v2")}
NAMES = {"billing": "Google Play Billing", "ads": "Google Mobile Ads", "consent": "the consent form (UMP)",
         "games": "Play Games Services"}
SETS = {"billing": ["billing"], "ads": ["ads", "consent"], "both": ["billing", "ads", "consent"],
        "games": ["games"], "billing-games": ["billing", "games"], "ads-games": ["ads", "consent", "games"],
        "both-games": ["billing", "ads", "consent", "games"]}
# the networks for AdMob's mediation: our name, the adapter (Google's), and its version (None: the newest that
# goes with our Google Mobile Ads; each network's page: developers.google.com/admob/android/mediation/NAME)
SOURCES = {"applovin": ("com.google.ads.mediation", "applovin"),
           "unity": ("com.google.ads.mediation", "unity"),
           "liftoff": ("com.google.ads.mediation", "vungle"),          # Liftoff Monetize, once Vungle
           "mintegral": ("com.google.ads.mediation", "mintegral"),
           "pangle": ("com.google.ads.mediation", "pangle"),
           "meta": ("com.google.ads.mediation", "facebook")}           # Meta Audience Network
SOURCE_VERSIONS = {name: None for name in SOURCES}
# a network whose adapter does not name its SDK (Google's page has the game add it beside the adapter): the SDK at
# the adapter's version less its last part (unity 4.22.0.0: com.unity3d.ads:unity-ads:4.22.0)
SOURCE_SDKS = {"unity": ("com.unity3d.ads", "unity-ads")}
# what R8 is told of a network beyond its own rules, in place of the -ignorewarnings keepable() leaves out: classes
# its SDK names but neither has nor needs (Pangle's TikTok Business SDK reaches for Play Billing only when the game
# has it; two of Pangle's own inner classes were shrunk out of its SDK before it shipped)
SOURCE_RULES = {"pangle": ["-dontwarn com.android.billingclient.api.**",
                           "-dontwarn com.bytedance.sdk.openadsdk.core.model.NetExtParams$RenderType",
                           "-dontwarn com.bytedance.sdk.openadsdk.core.settings.TTSdkSettings$FETCH_REQUEST_SOURCE"]}
# the build_android.sh repository names: Mintegral's and Pangle's SDKs are in their own (the lock says which)
REPOS = {"google": "https://dl.google.com/dl/android/maven2/", "central": "https://repo1.maven.org/maven2/",
         "mintegral": "https://dl-maven-android.mintegral.com/repository/mbridge_android_sdk_oversea/",
         "pangle": "https://artifact.bytedance.com/repository/pangle/"}
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "engine", "android")
A = "{http://schemas.android.com/apk/res/android}"
T = "{http://schemas.android.com/tools}"


def cache_dir():
    if os.environ.get("TOUGH_BILLING_CACHE"):
        return os.environ["TOUGH_BILLING_CACHE"]
    if sys.platform == "darwin":
        return os.path.expanduser("~/Library/Android/billing")
    return os.path.expanduser("~/Android/billing")


def fetch(url):
    try:
        with urllib.request.urlopen(url, timeout=60) as r:
            return r.read()
    except Exception:
        return None


def vkey(v):
    """1.2.10 > 1.2.9; 1.0.0 > 1.0.0-rc01 > 1.0.0-beta02 > 1.0.0-alpha03"""
    main, _, pre = v.partition("-")
    nums = [int(x) if x.isdigit() else 0 for x in re.split(r"[.]", main)]
    rank = {"alpha": 0, "beta": 1, "rc": 2}
    if pre:
        m = re.match(r"([a-zA-Z]+)(\d*)", pre)
        tail = (rank.get(m.group(1).lower(), 0), int(m.group(2) or 0)) if m else (0, 0)
    else:
        tail = (9, 0)
    return (nums + [0] * (4 - len(nums)), tail)


def plain(v):
    if isinstance(v, dict):
        v = v.get("strictly") or v.get("requires") or v.get("prefers") or ""
    return v.strip("[]()").split(",")[0].strip()


info_cache = {}


def info(g, a, v):
    """(repo, deps, constraints, file name) of one module at one version"""
    k = (g, a, v)
    if k in info_cache:
        return info_cache[k]
    path = f"{g.replace('.', '/')}/{a}/{v}/{a}-{v}"
    for repo, base in REPOS.items():
        mod = fetch(base + path + ".module")
        if mod:
            r = from_module(repo, g, a, v, json.loads(mod))
            break
        pom = fetch(base + path + ".pom")
        if pom:
            r = from_pom(repo, a, v, pom.decode("utf8", "replace"))
            break
    else:
        sys.exit(f"not found in either repository: {g}:{a}:{v}")
    info_cache[k] = r
    return r


def from_module(repo, g, a, v, m):
    def score(var):
        at = var.get("attributes", {})
        if at.get("org.gradle.usage") != "java-runtime" and "available-at" not in var:
            return -1
        if at.get("org.gradle.category", "library") != "library":
            return -1
        s = 0
        plat = at.get("org.jetbrains.kotlin.platform.type")
        if plat == "androidJvm":
            s += 4
        elif plat == "jvm":
            s += 2
        elif plat:
            return -1
        if at.get("com.android.build.api.attributes.BuildTypeAttr", "release") == "release":
            s += 1
        if at.get("org.gradle.jvm.environment") == "android":
            s += 1
        return s
    if all(var.get("attributes", {}).get("org.gradle.category") == "platform" for var in m["variants"]):
        var = m["variants"][0]                       # a bill of materials: versions for others, no file of its own
        return (repo, [], [(d["group"], d["module"], plain(d.get("version", ""))) for d in var.get("dependencyConstraints", [])], None)
    var = max(m["variants"], key=score)
    if score(var) < 0 and not any(v.get("files") or v.get("available-at") for v in m["variants"]):
        return (repo, [], [], None)                  # an empty stub (kotlin-stdlib-common from 2.0: in kotlin-stdlib now)
    if score(var) < 0:
        sys.exit(f"{g}:{a}:{v}: no runtime variant for Android")
    if "available-at" in var:                        # the real module lives elsewhere (Kotlin's multiplatform)
        at = var["available-at"]
        return (repo, [(at["group"], at["module"], plain(at["version"]))], [], None)
    deps = [(d["group"], d["module"], plain(d.get("version", ""))) for d in var.get("dependencies", [])]
    cons = [(d["group"], d["module"], plain(d.get("version", ""))) for d in var.get("dependencyConstraints", [])]
    files = [f["url"] for f in var.get("files", []) if f["url"].endswith((".aar", ".jar"))]
    return (repo, [d for d in deps if d[2]], [c for c in cons if c[2]], files[0] if files else None)


def inherited(p, props, versions):
    """A .pom's parents, nearest first: their properties, and the versions they set for the modules under them."""
    for _ in range(8):
        par = re.search(r"<parent>(.*?)</parent>", p, re.S)
        if not par:
            return
        f = lambda t: (re.search(f"<{t}>(.*?)</{t}>", par.group(1), re.S) or [None, ""])[1].strip()
        path = f"{f('groupId').replace('.', '/')}/{f('artifactId')}/{f('version')}/{f('artifactId')}-{f('version')}.pom"
        for base in REPOS.values():
            data = fetch(base + path)
            if data:
                break
        else:
            return
        p = re.sub(r"<!--.*?-->", "", data.decode("utf8", "replace"), flags=re.S)
        for k, val in re.findall(r"<([\w.-]+)>([^<]*)</\1>", (re.search(r"<properties>(.*?)</properties>", p, re.S) or [None, ""])[1]):
            props.setdefault(k, val)
        managed = re.search(r"<dependencyManagement>(.*?)</dependencyManagement>", p, re.S)
        for d in re.findall(r"<dependency>(.*?)</dependency>", managed.group(1) if managed else "", re.S):
            g = lambda t: (re.search(f"<{t}>(.*?)</{t}>", d, re.S) or [None, None])[1]
            if g("version"):
                versions.setdefault((g("groupId").strip(), g("artifactId").strip()), g("version").strip())


def from_pom(repo, a, v, p):
    p = re.sub(r"<!--.*?-->", "", p, flags=re.S)
    managed = re.search(r"<dependencyManagement>(.*?)</dependencyManagement>", p, re.S)
    whole = p
    p = re.sub(r"<dependencyManagement>.*?</dependencyManagement>", "", p, flags=re.S)
    props = dict(re.findall(r"<([\w.-]+)>([^<]*)</\1>", (re.search(r"<properties>(.*?)</properties>", p, re.S) or [None, ""])[1]))
    above = {}
    pk = re.search(r"<packaging>(\w+)</packaging>", p)
    pk = pk.group(1) if pk else "jar"
    deps = []
    block = re.search(r"<dependencies>(.*?)</dependencies>", p, re.S)
    for d in re.findall(r"<dependency>(.*?)</dependency>", block.group(1) if block else "", re.S):
        f = lambda t: (re.search(f"<{t}>(.*?)</{t}>", d, re.S) or [None, None])[1]
        if (f("scope") or "compile") in ("test", "provided", "system") or f("optional") == "true":
            continue
        dv = re.sub(r"\$\{([^}]+)\}", lambda m: props.get(m.group(1), m.group(0)), f("version") or "")
        if not dv or "$" in dv:                      # left to a parent
            if not above:
                inherited(whole, props, above)
                above[None] = 1
            dv = f("version") or above.get((f("groupId").strip(), f("artifactId").strip()), "")
            dv = re.sub(r"\$\{([^}]+)\}", lambda m: props.get(m.group(1), m.group(0)), dv)
        if not dv or "$" in dv:
            sys.exit(f"{a}:{v}: no version for {f('groupId')}:{f('artifactId')}")
        deps.append((f("groupId").strip(), f("artifactId").strip(), plain(dv)))
    if pk == "pom":                                  # a bill of materials: versions for others, no file of its own
        cons = []
        for d in re.findall(r"<dependency>(.*?)</dependency>", managed.group(1) if managed else "", re.S):
            f = lambda t: (re.search(f"<{t}>(.*?)</{t}>", d, re.S) or [None, None])[1]
            if f("version") and "$" not in f("version"):
                cons.append((f("groupId").strip(), f("artifactId").strip(), plain(f("version"))))
        return (repo, deps, cons, None)
    ext = "aar" if pk == "aar" else "jar"
    return (repo, deps, [], f"{a}-{v}.{ext}")


def resolve(roots):
    """roots: {(group, name): version}, the libraries asked for by name"""
    selected = dict(roots)
    while True:
        asked, cons, seen, todo = {}, {}, set(), list(roots)
        while todo:
            ga = todo.pop()
            if ga in seen:
                continue
            seen.add(ga)
            _, deps, cs, _ = info(*ga, selected[ga])
            for g, a, v in deps:
                asked.setdefault((g, a), []).append(v)
                if (g, a) not in selected:
                    selected[(g, a)] = v
                todo.append((g, a))
            for g, a, v in cs:
                cons.setdefault((g, a), []).append(v)
        new = dict(roots)
        for ga, vs in asked.items():
            new[ga] = max(vs + cons.get(ga, []) + ([roots[ga]] if ga in roots else []), key=vkey)
        # Kotlin's standard library took its jdk7/jdk8 parts into itself in 1.8, and before 1.9.20 publishes no
        # constraint for it: lined up by hand, as Kotlin's documentation says (else their classes are there twice)
        std = new.get(("org.jetbrains.kotlin", "kotlin-stdlib"))
        for ga in new:
            if std and ga[0] == "org.jetbrains.kotlin" and ga[1].startswith("kotlin-stdlib-"):
                new[ga] = max(new[ga], std, key=vkey)
        if new == selected:
            return {ga: v for ga, v in selected.items() if ga in seen}
        selected = new


def main():
    versions, sources, only = dict(VERSIONS), dict(SOURCE_VERSIONS), []
    for arg in sys.argv[1:]:
        lib, _, v = arg.partition("=")
        if not v and (lib in SETS or lib == "sources"):   # only these sets (the others are left as they are)
            only.append(lib)
            continue
        if lib in sources and v:
            sources[lib] = v
            continue
        if lib not in versions or not v:
            sys.exit("usage: play_libs.py [billing=VERSION] [ads=VERSION] [consent=VERSION] [games=VERSION] "
                     "[NETWORK=VERSION] [SET ... | sources]\n  networks: " + ", ".join(SOURCES))
        versions[lib] = v
    for name, libs in SETS.items():
        if only and name not in only:
            continue
        write(name, " and ".join(f"{NAMES[lib]} {versions[lib]}" for lib in libs),
              {LIBS[lib]: versions[lib] for lib in libs})
    if not only or "sources" in only:
        write_sources(versions, sources)


def pin(modules):
    """Each module's file: downloaded into the cache, its lock line, its manifest, its rules, its native code."""
    cache = cache_dir()
    lock, manifests, rules, min_sdk, native = [], [], [], 1, []
    for (g, a), v in sorted(modules.items()):
        repo, _, _, name = info(g, a, v)
        if not name:                                  # only a pointer to another module
            continue
        path = f"{g.replace('.', '/')}/{a}/{v}/{name}"
        local = os.path.join(cache, *path.split("/"))
        if not os.path.exists(local):
            data = fetch(REPOS[repo] + path)
            if data is None and name.endswith((".jar", ".aar")):    # a .pom that does not say it is an Android library
                other = name[:-3] + ("aar" if name.endswith(".jar") else "jar")
                data = fetch(REPOS[repo] + path[:-len(name)] + other)
                if data is not None:
                    name, path = other, path[:-len(name)] + other
                    local = os.path.join(cache, *path.split("/"))
            if data is None:
                sys.exit(f"cannot download {REPOS[repo] + path}")
            os.makedirs(os.path.dirname(local), exist_ok=True)
            with open(local, "wb") as f:
                f.write(data)
        data = open(local, "rb").read()
        sha = hashlib.sha256(data).hexdigest()
        pkg = "-"
        if name.endswith(".jar"):                    # a plain jar's rules ride in META-INF/proguard (OkHttp's do)
            z = zipfile.ZipFile(io.BytesIO(data))
            for n in sorted(z.namelist()):
                if n.startswith("META-INF/proguard/") and n.endswith((".pro", ".txt")):
                    text = keepable(z.read(n).decode("utf8", "replace").strip(), f"{g}:{a}:{v}")
                    if text:
                        rules.append(f"# ---- {g}:{a}:{v} ({n})\n{text}\n")
        if name.endswith(".aar"):
            z = zipfile.ZipFile(io.BytesIO(data))
            names = z.namelist()
            abis = sorted({n.split("/")[1] for n in names if n.startswith("jni/") and n.endswith(".so")})
            for n in names:
                if n.startswith("jni/") and n.endswith(".so"):
                    bad = unaligned(z.read(n))
                    if bad:
                        sys.exit(f"{g}:{a}:{v}: {n} {bad}: Google Play refuses it; another version of it is needed")
            if abis:
                native.append(f"{g}:{a}:{v} ({' '.join(abis)})")
            man = ET.fromstring(z.read("AndroidManifest.xml"))
            pkg = man.get("package") or "-"
            sdk = man.find("uses-sdk")
            if sdk is not None and sdk.get(A + "minSdkVersion"):
                min_sdk = max(min_sdk, int(sdk.get(A + "minSdkVersion")))
            manifests.append((f"{g}:{a}:{v}", man))
            if "proguard.txt" in names:
                text = keepable(z.read("proguard.txt").decode("utf8", "replace").strip(), f"{g}:{a}:{v}")
                if text:
                    rules.append(f"# ---- {g}:{a}:{v}\n{text}\n")
            has_res = any(n.startswith("res/") and not n.endswith("/") for n in names)
            if not has_res:
                pkg = pkg + ":nores"
        lock.append(f"{sha} {repo} {path} {pkg}")
    return lock, manifests, rules, min_sdk, native


def keepable(text, who):
    """A library's rules less those that would reach past it: -ignorewarnings (Pangle's) would hide every missing
    class of every library from R8, and a missing class is a crash when that code runs."""
    lines = text.splitlines()
    kept = [l for l in lines if l.split("#")[0].strip() != "-ignorewarnings"]
    if len(kept) != len(lines):
        print(f"{who}: its -ignorewarnings is left out of the rules", file=sys.stderr)
    return "\n".join(kept).strip()


def unaligned(so):
    """What is wrong with a native library for 16 KB pages, or None: every loaded segment of a 64-bit library must
    be aligned to 16 KB at least (a 32-bit one runs only on phones with 4 KB pages)."""
    if so[:4] != b"\x7fELF" or so[4] != 2:          # not 64-bit
        return None
    end = "<" if so[5] == 1 else ">"
    phoff, = struct.unpack_from(end + "Q", so, 0x20)
    phentsize, phnum = struct.unpack_from(end + "HH", so, 0x36)
    for i in range(phnum):
        o = phoff + i * phentsize
        kind, = struct.unpack_from(end + "I", so, o)
        align, = struct.unpack_from(end + "Q", so, o + 0x30)
        if kind == 1 and align < 16384:                # PT_LOAD
            return f"is laid out for {align // 1024} KB pages, not 16 KB"
    return None


def write_files(stem, title, lock, manifests, rules, min_sdk, native):
    os.makedirs(os.path.dirname(stem), exist_ok=True)
    with open(stem + ".lock", "w", newline="\n") as f:
        f.write(f"# {title} and the libraries beneath: written by tools/play_libs.py, not by hand.\n")
        f.write(f"# sha256 repository path package (':nores': the library has no resources). The oldest Android: {min_sdk}\n")
        for n in native:
            f.write(f"# native code: {n}\n")
        f.write(f"min-sdk {min_sdk}\n")
        f.write("\n".join(lock) + ("\n" if lock else ""))
    with open(stem + ".pro", "w", newline="\n") as f:
        f.write(f"# The shrinker's rules that come with {title} and the libraries beneath.\n")
        f.write("# Written by tools/play_libs.py from each library's proguard.txt, not by hand.\n\n")
        f.write("\n".join(rules))
    part = merge(manifests, title)
    with open(stem + ".xml", "w", newline="\n") as f:
        f.write(part)
    # the build fills in ${applicationId} alone: any other placeholder would reach the manifest as it is
    for left in sorted(set(re.findall(r"\$\{(\w+)\}", part)) - {"applicationId"}):
        print(f"{os.path.basename(stem)}: the manifest part still has ${{{left}}}, which build_android.sh does not fill in", file=sys.stderr)


def write(set_name, title, roots):
    modules = resolve(roots)
    lock, manifests, rules, min_sdk, native = pin(modules)
    write_files(os.path.join(OUT, set_name), title, lock, manifests, rules, min_sdk, native)
    print(f"{set_name}: {title}: {len(lock)} files, oldest Android {min_sdk}; cache {cache_dir()}")


def newest_adapter(g, a, ads):
    """The newest release of an adapter whose Google Mobile Ads is not newer than ours."""
    meta = fetch(REPOS["google"] + f"{g.replace('.', '/')}/{a}/maven-metadata.xml")
    if not meta:
        sys.exit(f"{g}:{a}: not found on Google's repository")
    found = [v for v in re.findall(r"<version>([^<]+)</version>", meta.decode()) if "-" not in v]
    for v in sorted(found, key=vkey, reverse=True)[:40]:
        _, deps, _, _ = info(g, a, v)
        gma = [dv for dg, da, dv in deps if dg == "com.google.android.gms" and da.startswith("play-services-ads")]
        if all(vkey(x) <= vkey(ads) for x in gma):
            return v
    sys.exit(f"{g}:{a}: no recent version goes with Google Mobile Ads {ads}")


def closure(root, versions):
    """The modules one module brings in, at the versions given."""
    seen, todo = set(), [root]
    while todo:
        ga = todo.pop()
        if ga in seen:
            continue
        seen.add(ga)
        _, deps, _, _ = info(*ga, versions[ga])
        todo += [(g, a) for g, a, _ in deps]
    return seen


def write_sources(versions, sources):
    """engine/android/ads/NAME.*: each network's adapter and SDK, and the newer versions it needs of what the sets
    with ads have already (Gradle's way: the highest version asked for wins; the build then takes the network's
    version of such a library in place of the set's)."""
    ad_sets = [name for name, libs in SETS.items() if "ads" in libs]
    picked = {}
    for name, (g, a) in SOURCES.items():
        picked[name] = sources[name] or newest_adapter(g, a, versions["ads"])
    adapters = {SOURCES[n]: v for n, v in picked.items()}
    sdks = {n: SOURCE_SDKS[n] for n in picked if n in SOURCE_SDKS}
    adapters.update({sdks[n]: picked[n].rsplit(".", 1)[0] for n in sdks})
    roots = lambda s: {LIBS[lib]: versions[lib] for lib in SETS[s]}
    joint = resolve({**roots("ads"), **adapters})
    base = resolve(roots("ads"))
    # what each network brings, at the versions all of them together come out at (so that any of them side by
    # side hold one version of each library): its own libraries, and the set's that it moves on
    own = {}
    for name, (g, a) in SOURCES.items():
        own[name] = {ga: joint[ga] for r in [(g, a)] + ([sdks[name]] if name in sdks else [])
                     for ga in closure(r, joint) if base.get(ga) != joint[ga]}
    carried = {}
    for mods in own.values():
        carried.update(mods)
    # every other set with ads, with every network in it, must come out the same: what the set has and a network
    # moves on is in that network's lock, and a network's library is not at another version beside that set
    for s in ad_sets:
        if s == "ads":
            continue
        have, alls = resolve(roots(s)), resolve({**roots(s), **adapters})
        for ga, v in sorted(alls.items()):
            if ga in have and have[ga] != v and carried.get(ga) != v:
                sys.exit(f"the networks would move {ga[0]}:{ga[1]} from {have[ga]} (the {s} set's) to {v}, which no "
                         f"network's lock says: move {s}'s libraries on first, or give a network an older adapter")
            # the set holds a newer version than the networks need (the store pulls it on): Gradle's way, it stays,
            # and the build takes the newer of the two
            if ga in carried and carried[ga] != v and not (have.get(ga) == v and vkey(v) > vkey(carried[ga])):
                sys.exit(f"{ga[0]}:{ga[1]} comes out at {carried[ga]} beside the ads set but {v} beside {s}")
    for name, (g, a) in SOURCES.items():
        lock, manifests, rules, min_sdk, native = pin(own[name])
        if name in SOURCE_RULES:
            rules.append("# ---- tools/play_libs.py (SOURCE_RULES)\n" + "\n".join(SOURCE_RULES[name]) + "\n")
        # a library of the set's whose newer version is only a name now (its classes went into another): left out
        drops = [f"drop {ga[0].replace('.', '/')}/{ga[1]}" for ga in sorted(own[name])
                 if ga in base and not info(*ga, own[name][ga])[3]]
        moved = [f"{ga[1]} {base[ga]} -> {v}" for ga, v in sorted(own[name].items()) if ga in base]
        title = f"AdMob's {name} adapter {picked[name]} (mediation)"
        write_files(os.path.join(OUT, "ads", name), title, lock + drops, manifests, rules, min_sdk, native)
        print(f"ads/{name}: {g}:{a}:{picked[name]}: {len(lock)} files, oldest Android {min_sdk}"
              + (f"; moves on: {', '.join(moved)}" if moved else "")
              + (f"; native code: {'; '.join(native)}" if native else ""))


def merge(manifests, title):
    """The libraries' manifests as one: what goes in <manifest>, then what goes in <application>.
    The same element from two libraries (by its tag and android:name) is one, its children joined."""
    ET.register_namespace("android", A[1:-1])
    top, app, removed = {}, {}, set()

    def key(e):
        return (e.tag, e.get(A + "name") or ET.tostring(e))

    def clean(e):
        for at in list(e.attrib):
            if at.startswith(T):
                del e.attrib[at]
        for c in e:
            clean(c)
        return e

    def join(into, e):
        for at, val in e.attrib.items():
            into.attrib.setdefault(at, val)
        have = {key(c) for c in into}
        for c in e:
            if key(c) not in have:
                into.append(c)

    for _, man in manifests:
        for e in man:
            if e.tag in ("uses-sdk", "application"):
                continue
            if e.get(T + "node") == "remove":
                removed.add(key(e))
                continue
            k = key(e)
            if e.tag == "queries":
                k = ("queries", "")
            if k in top:
                join(top[k], clean(e))
            else:
                top[k] = clean(e)
        a = man.find("application")
        for e in (a if a is not None else []):
            if e.get(T + "node") == "remove":
                removed.add(key(e))
                continue
            k = key(e)
            if k in app:
                join(app[k], clean(e))
            else:
                app[k] = clean(e)

    def text(items):
        out = []
        for k, e in items.items():
            if k in removed:
                continue
            ET.indent(e, space="    ", level=1)
            s = ET.tostring(e, encoding="unicode").strip()
            out.append("    " + s.replace(' xmlns:android="http://schemas.android.com/apk/res/android"', ""))
        return "\n".join(out)

    return (f"<!-- What {title} and the libraries beneath add to the manifest: written by\n"
            f"     tools/play_libs.py, not by hand. build_android.sh puts the part above the line in <manifest>,\n"
            f"     the part below it in <application>, with the game's id for ${{applicationId}}. -->\n"
            + text(top) + "\n<!-- application -->\n" + text(app) + "\n")


if __name__ == "__main__":
    main()
