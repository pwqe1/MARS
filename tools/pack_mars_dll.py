import hashlib
import json
import os
import sys


def compute_sources_sha256(paths):
    h = hashlib.sha256()
    for p in paths:
        if os.path.exists(p):
            h.update(os.path.basename(p).encode("utf-8"))
            with open(p, "rb") as f:
                for chunk in iter(lambda: f.read(65536), b""):
                    h.update(chunk)
    return h.hexdigest()


def resolve_loader_version(source_paths, force_bump=False):
    tools_dir = os.path.dirname(os.path.abspath(__file__))
    root_dir = os.path.dirname(tools_dir)
    ver_path = os.path.join(root_dir, "server", "loader_version.json")
    db_path = os.path.join(root_dir, "server", "mars_db.json")
    loader_cpp = os.path.join(root_dir, "src", "loader", "mars_loader.cpp")

    src_hash = compute_sources_sha256(list(source_paths) + [loader_cpp])
    build_num = 18
    version = f"2.{build_num:04d}"

    if os.path.exists(ver_path):
        try:
            with open(ver_path, "r", encoding="utf-8") as vf:
                meta = json.load(vf)
            prev_num = int(meta.get("build_num", 18))
            prev_hash = meta.get("source_sha256", "")
            if force_bump or (prev_hash and prev_hash != src_hash):
                build_num = prev_num + 1
            else:
                build_num = prev_num
            version = f"2.{build_num:04d}"
        except Exception:
            pass

    with open(ver_path, "w", encoding="utf-8") as vf:
        json.dump({
            "version": version,
            "build_num": build_num,
            "source_sha256": src_hash,
        }, vf, indent=2)

    if os.path.exists(db_path):
        try:
            with open(db_path, "r", encoding="utf-8") as df:
                db = json.load(df)
            if db.get("loader_version") != version:
                db["loader_version"] = version
                with open(db_path, "w", encoding="utf-8") as df:
                    json.dump(db, df, indent=2)
        except Exception:
            pass

    return version


def write_array(f, name, path):
    data = open(path, "rb").read()
    f.write(f"static constexpr size_t {name}Size = {len(data)};\n")
    f.write(f"static const unsigned char {name}Bytes[] = {{\n")
    for i in range(0, len(data), 24):
        chunk = data[i:i+24]
        f.write("  " + ",".join(f"0x{b:02X}" for b in chunk) + ",\n")
    f.write("};\n\n")


args = [a for a in sys.argv[1:] if a != "--bump"]
force_bump = "--bump" in sys.argv[1:]
out_hdr = args[-1]
dll_paths = args[:-1]

loader_ver = resolve_loader_version(dll_paths, force_bump=force_bump)
print(f"    -> Loader Version: v{loader_ver}")

if len(dll_paths) != 8:
    raise SystemExit(f"Expected 8 DLL paths, got {len(dll_paths)}")

with open(out_hdr, "w") as f:
    f.write("#pragma once\n\n")
    f.write(f'static constexpr const wchar_t* kLoaderVersion = L"{loader_ver}";\n\n')
    write_array(f, "kEmbeddedMarsDll", dll_paths[0])
    write_array(f, "kEmbeddedRepoBridgeDll", dll_paths[1])
    write_array(f, "kEmbeddedRepoManagedDll", dll_paths[2])
    write_array(f, "kEmbeddedBtd6Dll", dll_paths[3])
    write_array(f, "kEmbeddedMiSideDll", dll_paths[4])
    write_array(f, "kEmbeddedHasteBridgeDll", dll_paths[5])
    write_array(f, "kEmbeddedHasteManagedDll", dll_paths[6])
    write_array(f, "kEmbeddedAlienIsoDll", dll_paths[7])
