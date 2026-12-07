"""Pin Google Play Billing, and everything it needs, for build_android.sh.

Google Play takes payments in an app only through its own library (Play Billing); the engine uses it the way
it uses Direct3D: as the one door, and only in a game that sells something. This tool is run by hand, when the
library is to be moved to a newer version (Google Play asks for one every year or so):

    python tools/play_billing.py            # the version below
    python tools/play_billing.py 9.2.0

It works out what the library depends on (Gradle's way: each module's .module file when it has one, its
.pom otherwise; the highest version asked for wins, and a module's constraints line its family up), downloads
the files into the cache build_android.sh uses, and writes three files the build reads, to be looked over and
committed:
    engine/android/billing.lock   every file: its SHA-256, where it comes from, its package (for its R class)
    engine/android/billing.xml    what the libraries add to the manifest (permissions, activities, services)
    engine/android/billing.pro    the libraries' own rules for the shrinker (R8)
The build downloads only what the lock names, and only a file whose SHA-256 matches.
"""
import hashlib, io, json, os, re, sys, urllib.request, zipfile
import xml.etree.ElementTree as ET

VERSION = "9.1.0"
ROOT = ("com.android.billingclient", "billing")
REPOS = {"google": "https://dl.google.com/dl/android/maven2/", "central": "https://repo1.maven.org/maven2/"}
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
    if score(var) < 0:
        sys.exit(f"{g}:{a}:{v}: no runtime variant for Android")
    if "available-at" in var:                        # the real module lives elsewhere (Kotlin's multiplatform)
        at = var["available-at"]
        return (repo, [(at["group"], at["module"], plain(at["version"]))], [], None)
    deps = [(d["group"], d["module"], plain(d.get("version", ""))) for d in var.get("dependencies", [])]
    cons = [(d["group"], d["module"], plain(d.get("version", ""))) for d in var.get("dependencyConstraints", [])]
    files = [f["url"] for f in var.get("files", []) if f["url"].endswith((".aar", ".jar"))]
    return (repo, [d for d in deps if d[2]], [c for c in cons if c[2]], files[0] if files else None)


def from_pom(repo, a, v, p):
    p = re.sub(r"<!--.*?-->", "", p, flags=re.S)
    managed = re.search(r"<dependencyManagement>(.*?)</dependencyManagement>", p, re.S)
    p = re.sub(r"<dependencyManagement>.*?</dependencyManagement>", "", p, flags=re.S)
    props = dict(re.findall(r"<([\w.-]+)>([^<]*)</\1>", (re.search(r"<properties>(.*?)</properties>", p, re.S) or [None, ""])[1]))
    pk = re.search(r"<packaging>(\w+)</packaging>", p)
    pk = pk.group(1) if pk else "jar"
    deps = []
    block = re.search(r"<dependencies>(.*?)</dependencies>", p, re.S)
    for d in re.findall(r"<dependency>(.*?)</dependency>", block.group(1) if block else "", re.S):
        f = lambda t: (re.search(f"<{t}>(.*?)</{t}>", d, re.S) or [None, None])[1]
        if (f("scope") or "compile") in ("test", "provided", "system") or f("optional") == "true":
            continue
        dv = re.sub(r"\$\{([^}]+)\}", lambda m: props.get(m.group(1), m.group(0)), f("version") or "")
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


def resolve(version):
    selected = {ROOT: version}
    while True:
        asked, cons, seen, todo = {}, {}, set(), [ROOT]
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
        new = {ROOT: version}
        for ga, vs in asked.items():
            new[ga] = max(vs + cons.get(ga, []), key=vkey)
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
    version = sys.argv[1] if len(sys.argv) > 1 else VERSION
    modules = resolve(version)
    cache = cache_dir()
    lock, manifests, rules, min_sdk = [], [], [], 1
    for (g, a), v in sorted(modules.items()):
        repo, _, _, name = info(g, a, v)
        if not name:                                  # only a pointer to another module
            continue
        path = f"{g.replace('.', '/')}/{a}/{v}/{name}"
        local = os.path.join(cache, *path.split("/"))
        if not os.path.exists(local):
            data = fetch(REPOS[repo] + path)
            if data is None:
                sys.exit(f"cannot download {REPOS[repo] + path}")
            os.makedirs(os.path.dirname(local), exist_ok=True)
            with open(local, "wb") as f:
                f.write(data)
        data = open(local, "rb").read()
        sha = hashlib.sha256(data).hexdigest()
        pkg = "-"
        if name.endswith(".aar"):
            z = zipfile.ZipFile(io.BytesIO(data))
            names = z.namelist()
            if any(n.startswith("jni/") for n in names):
                sys.exit(f"{name} carries native code: the build does not take that yet")
            man = ET.fromstring(z.read("AndroidManifest.xml"))
            pkg = man.get("package") or "-"
            sdk = man.find("uses-sdk")
            if sdk is not None and sdk.get(A + "minSdkVersion"):
                min_sdk = max(min_sdk, int(sdk.get(A + "minSdkVersion")))
            manifests.append((f"{g}:{a}:{v}", man))
            if "proguard.txt" in names:
                text = z.read("proguard.txt").decode("utf8", "replace").strip()
                if text:
                    rules.append(f"# ---- {g}:{a}:{v}\n{text}\n")
            has_res = any(n.startswith("res/") and not n.endswith("/") for n in names)
            if not has_res:
                pkg = pkg + ":nores"
        lock.append(f"{sha} {repo} {path} {pkg}")
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "billing.lock"), "w", newline="\n") as f:
        f.write(f"# Google Play Billing {version} and what it needs: written by tools/play_billing.py, not by hand.\n")
        f.write(f"# sha256 repository path package (':nores': the library has no resources). The oldest Android: {min_sdk}\n")
        f.write(f"min-sdk {min_sdk}\n")
        f.write("\n".join(lock) + "\n")
    with open(os.path.join(OUT, "billing.pro"), "w", newline="\n") as f:
        f.write(f"# The shrinker's rules that come with Google Play Billing {version} and what it needs.\n")
        f.write("# Written by tools/play_billing.py from each library's proguard.txt, not by hand.\n\n")
        f.write("\n".join(rules))
    with open(os.path.join(OUT, "billing.xml"), "w", newline="\n") as f:
        f.write(merge(manifests, version))
    print(f"billing {version}: {len(lock)} files, oldest Android {min_sdk}; cache {cache}")


def merge(manifests, version):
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

    return (f"<!-- What Google Play Billing {version} and its libraries add to the manifest: written by\n"
            f"     tools/play_billing.py, not by hand. build_android.sh puts the part above the line in <manifest>,\n"
            f"     the part below it in <application>, with the game's id for ${{applicationId}}. -->\n"
            + text(top) + "\n<!-- application -->\n" + text(app) + "\n")


if __name__ == "__main__":
    main()
