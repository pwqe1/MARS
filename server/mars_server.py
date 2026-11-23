#!/usr/bin/env python3
"""
MARS Licensing
Runs on port 17880:
  - Loader API        : http://127.0.0.1:17880
  - Owner Admin Panel : http://127.0.0.1:17880/admin
"""

import hashlib
from html import escape as html_escape
import json
import os
import secrets
import threading
import time
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

SERVER_DIR = os.path.dirname(os.path.abspath(__file__))
BASE_DIR   = os.path.dirname(SERVER_DIR)
DB_PATH    = os.path.join(SERVER_DIR, "mars_db.json")
PORT       = 17880
LOADER_VERSION = "2.0018"
_DB_LOCK = threading.RLock()
_LOADER_CACHE_LOCK = threading.Lock()
_LOADER_BIN_CACHE = {"mtime_ns": 0, "size": 0, "sha256": ""}

DUR_MAP = {
    "1D":   (1 * 86400,   "1 Day"),
    "7D":   (7 * 86400,   "7 Days"),
    "30D":  (30 * 86400,  "30 Days"),
    "LIFE": (999 * 86400, "Lifetime"),
}


def get_loader_release_info(db: dict) -> dict:
    ver = db.get("loader_version", LOADER_VERSION)
    ver_file = os.path.join(SERVER_DIR, "loader_version.json")
    if os.path.exists(ver_file):
        try:
            with open(ver_file, "r", encoding="utf-8") as vf:
                meta = json.load(vf)
            if meta.get("version"):
                ver = str(meta["version"]).strip()
        except Exception:
            pass

    exe_path = os.path.join(BASE_DIR, "MARSLoader.exe")
    sha = ""
    size = 0
    available = False
    if os.path.exists(exe_path):
        try:
            st = os.stat(exe_path)
            with _LOADER_CACHE_LOCK:
                if (
                    _LOADER_BIN_CACHE["mtime_ns"] == st.st_mtime_ns
                    and _LOADER_BIN_CACHE["size"] == st.st_size
                    and _LOADER_BIN_CACHE["sha256"]
                ):
                    sha = _LOADER_BIN_CACHE["sha256"]
                    size = _LOADER_BIN_CACHE["size"]
                    available = size > 65536
                else:
                    with open(exe_path, "rb") as ef:
                        data = ef.read()
                    if len(data) > 65536 and data[:2] == b"MZ":
                        sha = hashlib.sha256(data).hexdigest()
                        size = len(data)
                        available = True
                        _LOADER_BIN_CACHE["mtime_ns"] = st.st_mtime_ns
                        _LOADER_BIN_CACHE["size"] = size
                        _LOADER_BIN_CACHE["sha256"] = sha
        except Exception:
            pass

    return {
        "version": ver,
        "sha256": sha,
        "size": size,
        "available": available,
    }


def now_ts() -> int:
    return int(time.time())


def fmt_time(ts: int) -> str:
    if not ts:
        return "Never"
    return datetime.fromtimestamp(ts).strftime("%Y-%m-%d %H:%M:%S")


def fmt_remaining(exp_ts: int) -> str:
    rem = exp_ts - now_ts()
    if rem <= 0:
        return "Expired"
    days = rem // 86400
    hours = (rem % 86400) // 3600
    mins = (rem % 3600) // 60
    if days > 365:
        return f"{days}d left"
    if days > 0:
        return f"{days}d {hours}h left"
    if hours > 0:
        return f"{hours}h {mins}m left"
    return f"{mins}m left"


def hash_pw(pw: str) -> str:
    return hashlib.sha256(("MARS_SALT_v2::" + pw).encode("utf-8")).hexdigest()


def make_key_code(prod_id: str, dur_tag: str) -> str:
    p1 = secrets.token_hex(2).upper()
    p2 = secrets.token_hex(2).upper()
    return f"MARS-{prod_id.upper()}-{dur_tag.upper()}-{p1}-{p2}"


def load_db() -> dict:
    with _DB_LOCK:
        if os.path.exists(DB_PATH):
            try:
                with open(DB_PATH, "r", encoding="utf-8") as f:
                    db = json.load(f)
                prods = db.setdefault("products", {})
                dirty = False
                if "REPO" not in prods:
                    prods["REPO"] = {
                        "id": "REPO",
                        "name": "R.E.P.O.",
                        "process": "REPO.exe",
                        "pe_stamp": "",
                        "pe_size": "",
                        "dll_file": "MARS_REPO_Bridge.dll",
                        "status": "Operational",
                        "driver_mode": "Unity Mono (Ring 3)"
                    }
                    dirty = True
                if "BTD6" not in prods:
                    prods["BTD6"] = {
                        "id": "BTD6",
                        "name": "Bloons TD 6",
                        "process": "BloonsTD6.exe",
                        "pe_stamp": "",
                        "pe_size": "",
                        "dll_file": "MARS_BTD6.dll",
                        "status": "Operational",
                        "driver_mode": "Unity IL2CPP (Ring 3)"
                    }
                    dirty = True
                if "MISIDE" not in prods:
                    prods["MISIDE"] = {
                        "id": "MISIDE",
                        "name": "MiSide",
                        "process": "MiSideFull.exe",
                        "pe_stamp": "",
                        "pe_size": "",
                        "dll_file": "MARS_MiSide.dll",
                        "status": "Operational",
                        "driver_mode": "Unity IL2CPP (Ring 3)"
                    }
                    dirty = True
                if "HASTE" not in prods:
                    prods["HASTE"] = {
                        "id": "HASTE",
                        "name": "Haste",
                        "process": "Haste.exe",
                        "pe_stamp": "",
                        "pe_size": "",
                        "dll_file": "MARS_Haste_Bridge.dll",
                        "status": "Operational",
                        "driver_mode": "Unity Mono (Ring 3)"
                    }
                    dirty = True
                if "ALIEN" not in prods:
                    prods["ALIEN"] = {
                        "id": "ALIEN",
                        "name": "Alien: Isolation",
                        "process": "AI.exe",
                        "pe_stamp": "",
                        "pe_size": "",
                        "dll_file": "MARS_AlienIso.dll",
                        "status": "Operational",
                        "driver_mode": "Native x86 Hook (Ring 3)"
                    }
                    dirty = True
                removed_prods = ("MW3", "RST", "HYP", "PLAGUE", "LEAF")
                for rpid in removed_prods:
                    if rpid in prods:
                        prods.pop(rpid, None)
                        dirty = True
                db_keys = db.get("keys", {})
                for kcode in [k for k, v in db_keys.items() if v.get("product_id") in removed_prods]:
                    db_keys.pop(kcode, None)
                    dirty = True
                for uobj in db.get("users", {}).values():
                    for rpid in removed_prods:
                        if rpid in uobj.get("subscriptions", {}):
                            uobj["subscriptions"].pop(rpid, None)
                            dirty = True
                for uname, uobj in db.get("users", {}).items():
                    subs = uobj.get("subscriptions", {})
                    for pid in list(subs.keys()):
                        if not user_has_valid_key(db, uname, pid):
                            subs.pop(pid, None)
                            dirty = True
                if dirty:
                    save_db(db)
                return db
            except Exception:
                pass

    k7  = make_key_code("RON", "7D")
    k30 = make_key_code("RON", "30D")
    klf = make_key_code("RON", "LIFE")
    kr7 = make_key_code("REPO", "7D")
    krl = make_key_code("REPO", "LIFE")
    kb6  = make_key_code("BTD6", "LIFE")
    kms  = make_key_code("MISIDE", "LIFE")
    khst = make_key_code("HASTE", "LIFE")
    kaln = make_key_code("ALIEN", "LIFE")
    db = {
        "loader_version": LOADER_VERSION,
        "products": {
            "RON": {
                "id": "RON",
                "name": "Ready or Not",
                "process": "ReadyOrNotSteam-Win64-Shipping.exe",
                "pe_stamp": "0xF22D401F",
                "pe_size": "0x096E8000",
                "dll_file": "MARS_RoN.dll",
                "status": "Operational",
                "driver_mode": "UserMode (Ring 3)"
            },
            "REPO": {
                "id": "REPO",
                "name": "R.E.P.O.",
                "process": "REPO.exe",
                "pe_stamp": "",
                "pe_size": "",
                "dll_file": "MARS_REPO_Bridge.dll",
                "status": "Operational",
                "driver_mode": "Unity Mono (Ring 3)"
            },
            "BTD6": {
                "id": "BTD6",
                "name": "Bloons TD 6",
                "process": "BloonsTD6.exe",
                "pe_stamp": "",
                "pe_size": "",
                "dll_file": "MARS_BTD6.dll",
                "status": "Operational",
                "driver_mode": "Unity IL2CPP (Ring 3)"
            },
            "MISIDE": {
                "id": "MISIDE",
                "name": "MiSide",
                "process": "MiSideFull.exe",
                "pe_stamp": "",
                "pe_size": "",
                "dll_file": "MARS_MiSide.dll",
                "status": "Operational",
                "driver_mode": "Unity IL2CPP (Ring 3)"
            },
            "HASTE": {
                "id": "HASTE",
                "name": "Haste",
                "process": "Haste.exe",
                "pe_stamp": "",
                "pe_size": "",
                "dll_file": "MARS_Haste_Bridge.dll",
                "status": "Operational",
                "driver_mode": "Unity Mono (Ring 3)"
            },
            "ALIEN": {
                "id": "ALIEN",
                "name": "Alien: Isolation",
                "process": "AI.exe",
                "pe_stamp": "",
                "pe_size": "",
                "dll_file": "MARS_AlienIso.dll",
                "status": "Operational",
                "driver_mode": "Native x86 Hook (Ring 3)"
            }
        },
        "users": {},
        "keys": {
            k7:   {"key": k7,   "product_id": "RON",    "duration_sec": 7 * 86400,   "label": "7 Days",   "used_by": None, "used_at": 0},
            k30:  {"key": k30,  "product_id": "RON",    "duration_sec": 30 * 86400,  "label": "30 Days",  "used_by": None, "used_at": 0},
            klf:  {"key": klf,  "product_id": "RON",    "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
            kr7:  {"key": kr7,  "product_id": "REPO",   "duration_sec": 7 * 86400,   "label": "7 Days",   "used_by": None, "used_at": 0},
            krl:  {"key": krl,  "product_id": "REPO",   "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
            kb6:  {"key": kb6,  "product_id": "BTD6",   "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
            kms:  {"key": kms,  "product_id": "MISIDE", "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
            khst: {"key": khst, "product_id": "HASTE",  "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
            kaln: {"key": kaln, "product_id": "ALIEN",  "duration_sec": 999 * 86400, "label": "Lifetime", "used_by": None, "used_at": 0},
        },
        "banned_hwids": {},
        "security_logs": [
            {"time": fmt_time(now_ts()), "event": "MARS Server initialized and ready."}
        ]
    }
    save_db(db)
    return db


def save_db(db: dict) -> None:
    with _DB_LOCK:
        tmp_path = f"{DB_PATH}.tmp.{threading.get_ident()}"
        with open(tmp_path, "w", encoding="utf-8") as f:
            json.dump(db, f, indent=2)
            f.flush()
            try:
                os.fsync(f.fileno())
            except Exception:
                pass
        os.replace(tmp_path, DB_PATH)


def log_event(db: dict, msg: str) -> None:
    db.setdefault("security_logs", []).insert(0, {
        "time": fmt_time(now_ts()),
        "event": msg
    })
    db["security_logs"] = db["security_logs"][:100]


def log_user_event(db: dict, username: str, msg: str) -> None:
    uname = (username or "").strip().lower()
    u = db.get("users", {}).get(uname)
    if not u:
        return
    u.setdefault("logs", []).insert(0, {
        "time": fmt_time(now_ts()),
        "event": msg
    })
    u["logs"] = u["logs"][:100]


def user_has_valid_key(db: dict, username: str, prod_id: str) -> bool:
    uname = (username or "").strip().lower()
    pid = (prod_id or "").strip().upper()
    if not uname or not pid:
        return False
    for kobj in db.get("keys", {}).values():
        if (kobj.get("used_by") or "").strip().lower() == uname and (kobj.get("product_id") or "").strip().upper() == pid:
            return True
    return False


def revoke_orphan_subscriptions(db: dict, affected_pairs: set) -> None:
    users = db.get("users", {})
    for uname, pid in affected_pairs:
        u = users.get(uname)
        if not u:
            continue
        if not user_has_valid_key(db, uname, pid):
            u.get("subscriptions", {}).pop(pid, None)


def get_user_licensed_products(db: dict, user: dict, username: str = "") -> list:
    if not username:
        for uname, uobj in db.get("users", {}).items():
            if uobj is user:
                username = uname
                break
    now = now_ts()
    out = []
    subs = user.get("subscriptions", {})
    for pid, exp_ts in list(subs.items()):
        if not user_has_valid_key(db, username, pid):
            subs.pop(pid, None)
            continue
        if exp_ts > now and pid in db.get("products", {}):
            p = db["products"][pid]
            out.append({
                "id": p["id"],
                "name": p["name"],
                "process": p["process"],
                "pe_stamp": p["pe_stamp"],
                "pe_size": p["pe_size"],
                "status": p["status"],
                "driver_mode": p.get("driver_mode", "UserMode"),
                "expires_at": exp_ts,
                "remaining": fmt_remaining(exp_ts)
            })
    return out


def admin_find_key_code(db: dict, key_query: str) -> str:
    kq = (key_query or "").strip()
    if not kq:
        return ""
    keys = db.get("keys", {})
    if kq in keys:
        return kq
    kq_up = kq.upper()
    if kq_up in keys:
        return kq_up
    for existing in keys:
        if existing.upper() == kq_up:
            return existing
    return ""


def admin_format_key_info(db: dict, kobj: dict) -> dict:
    pid = (kobj.get("product_id") or "").strip().upper()
    prod_name = db.get("products", {}).get(pid, {}).get("name", pid)
    used_by = kobj.get("used_by")
    used_at = int(kobj.get("used_at") or 0)
    info = {
        "key": kobj.get("key", ""),
        "product_id": pid,
        "product_name": prod_name,
        "duration_sec": int(kobj.get("duration_sec") or 0),
        "label": kobj.get("label", ""),
        "created_at": int(kobj.get("created_at") or 0),
        "status": "Redeemed" if used_by else "Unused",
        "used_by": used_by,
        "used_at": used_at,
        "used_at_str": fmt_time(used_at) if used_at else "Never",
        "user_banned": False,
        "sub_expires_at": 0,
        "sub_remaining": "N/A",
    }
    if used_by:
        u = db.get("users", {}).get(used_by.strip().lower())
        if u:
            info["user_banned"] = bool(u.get("banned"))
            exp_ts = int(u.get("subscriptions", {}).get(pid, 0) or 0)
            info["sub_expires_at"] = exp_ts
            info["sub_remaining"] = fmt_remaining(exp_ts) if exp_ts > now_ts() else "Expired"
        else:
            info["sub_remaining"] = "Account Deleted"
    return info


def admin_generate_keys(db: dict, prod_id: str, dur_tag: str, count: int = 1, actor: str = "Admin") -> dict:
    pid = (prod_id or "RON").strip().upper()
    dtag = (dur_tag or "7D").strip().upper()
    prod = db.get("products", {}).get(pid)
    if not prod:
        return {"ok": False, "message": f"Unknown product ID '{pid}'."}
    if dtag not in DUR_MAP:
        return {"ok": False, "message": f"Invalid duration '{dtag}'. Expected 1D, 7D, 30D, or LIFE."}
    try:
        cnt = max(1, min(25, int(count)))
    except Exception:
        cnt = 1

    sec, label = DUR_MAP[dtag]
    created_keys = []
    ts = now_ts()
    keys_map = db.setdefault("keys", {})
    for _ in range(cnt):
        new_key = make_key_code(pid, dtag)
        while new_key in keys_map:
            new_key = make_key_code(pid, dtag)
        keys_map[new_key] = {
            "key": new_key,
            "product_id": pid,
            "duration_sec": sec,
            "label": label,
            "created_at": ts,
            "used_by": None,
            "used_at": 0,
        }
        created_keys.append(new_key)

    prod_name = prod.get("name", pid)
    if cnt == 1:
        log_event(db, f"{actor} generated key: {created_keys[0]} ({pid} - {label})")
        msg = f"Generated Key: {created_keys[0]}"
    else:
        log_event(db, f"{actor} generated {cnt} keys ({pid} - {label})")
        msg = f"Generated {cnt} keys for {prod_name} ({label})."
    save_db(db)
    return {
        "ok": True,
        "message": msg,
        "keys": created_keys,
        "product_id": pid,
        "product_name": prod_name,
        "duration": dtag,
        "label": label,
    }


def admin_delete_key(db: dict, key_to_del: str, actor: str = "Admin") -> dict:
    raw = (key_to_del or "").strip()
    if raw == "__ALL_USED__":
        to_rm = [k for k, v in db.get("keys", {}).items() if v.get("used_by")]
        affected = set()
        for k in to_rm:
            v = db["keys"].pop(k)
            if v.get("used_by") and v.get("product_id"):
                affected.add((v["used_by"].strip().lower(), v["product_id"].strip().upper()))
        revoke_orphan_subscriptions(db, affected)
        log_event(db, f"{actor} deleted {len(to_rm)} used keys.")
        save_db(db)
        return {"ok": True, "deleted_count": len(to_rm), "message": f"Deleted {len(to_rm)} used keys."}

    if raw == "__ALL__":
        cnt = len(db.get("keys", {}))
        affected = {
            (v["used_by"].strip().lower(), v["product_id"].strip().upper())
            for v in db.get("keys", {}).values()
            if v.get("used_by") and v.get("product_id")
        }
        db["keys"] = {}
        revoke_orphan_subscriptions(db, affected)
        log_event(db, f"{actor} deleted all {cnt} license keys.")
        save_db(db)
        return {"ok": True, "deleted_count": cnt, "message": f"Deleted all {cnt} license keys."}

    actual = admin_find_key_code(db, raw)
    if not actual:
        return {"ok": False, "message": "Key not found."}

    v = db["keys"].pop(actual)
    if v.get("used_by") and v.get("product_id"):
        revoke_orphan_subscriptions(db, {(v["used_by"].strip().lower(), v["product_id"].strip().upper())})
    log_event(db, f"{actor} deleted key: {actual}")
    save_db(db)
    return {"ok": True, "deleted_count": 1, "key": actual, "message": f"Deleted key: {actual}"}


def admin_revoke_user_key(db: dict, target: str, key_to_revoke: str, actor: str = "Admin") -> dict:
    uname = (target or "").strip().lower()
    u = db.get("users", {}).get(uname)
    if not u:
        return {"ok": False, "message": f"User '{uname}' not found."}
    actual = admin_find_key_code(db, key_to_revoke)
    if not actual:
        return {"ok": False, "message": "Key not found."}
    used_by = (db["keys"][actual].get("used_by") or "").strip().lower()
    if used_by and used_by != uname:
        return {"ok": False, "message": f"Key belongs to '{used_by}', not '{uname}'."}

    v = db["keys"].pop(actual)
    pid = (v.get("product_id") or "").strip().upper()
    prod_name = db.get("products", {}).get(pid, {}).get("name", pid)
    revoke_orphan_subscriptions(db, {(uname, pid)})
    log_event(db, f"{actor} revoked key '{actual}' ({prod_name}) from '{uname}'.")
    log_user_event(db, uname, f"Key revoked by {actor}: {actual} ({prod_name})")
    save_db(db)
    return {"ok": True, "username": uname, "key": actual, "product_name": prod_name, "message": f"Revoked {prod_name} key from '{uname}'."}


def admin_generate_temp_password(length: int = 10) -> str:
    alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#"
    return "".join(secrets.choice(alphabet) for _ in range(length))


def admin_user_action(db: dict, target: str, action: str, reason: str = "", new_password: str = "", actor: str = "Admin") -> dict:
    uname = (target or "").strip().lower()
    act = (action or "").strip().lower()
    u = db.get("users", {}).get(uname)
    if not u:
        return {"ok": False, "message": f"User '{uname}' not found."}

    extra = {}
    if act == "delete_user":
        old_hwid = u.get("hwid", "")
        if old_hwid and old_hwid in db.get("banned_hwids", {}):
            del db["banned_hwids"][old_hwid]
        for k in [k for k, v in db.get("keys", {}).items() if (v.get("used_by") or "").strip().lower() == uname]:
            del db["keys"][k]
        del db["users"][uname]
        msg = f"Deleted user account '{uname}' (freed HWID {old_hwid or 'none'})."
    elif act == "clear_subs":
        for k in [k for k, v in db.get("keys", {}).items() if (v.get("used_by") or "").strip().lower() == uname]:
            del db["keys"][k]
        u["subscriptions"] = {}
        msg = f"Revoked all keys and subscriptions from '{uname}'."
    elif act == "reset_hwid":
        old_hwid = u.get("hwid", "")
        u["hwid"] = ""
        msg = f"Reset HWID for '{uname}' (was {old_hwid or 'unbound'}). Next login will lock their new motherboard."
    elif act == "reset_password":
        pw = (new_password or "").strip()
        if not pw:
            pw = admin_generate_temp_password(10)
        elif len(pw) < 4:
            return {"ok": False, "message": "New password must be at least 4 characters."}
        u["password_hash"] = hash_pw(pw)
        u["password_plain"] = pw
        msg = f"Reset password for '{uname}'."
        extra["new_password"] = pw
    elif act == "ban":
        ban_reason = (reason or "").strip() or "Banned by Owner"
        u["banned"] = True
        u["ban_reason"] = ban_reason
        if u.get("hwid"):
            db.setdefault("banned_hwids", {})[u["hwid"]] = f"{ban_reason} (Account: {uname})"
        msg = f"INSTANT-BANNED user '{uname}' and Motherboard HWID {u.get('hwid') or 'none'} ({ban_reason})."
    elif act == "unban":
        u["banned"] = False
        u["ban_reason"] = ""
        if u.get("hwid") and u["hwid"] in db.get("banned_hwids", {}):
            del db["banned_hwids"][u["hwid"]]
        msg = f"Unbanned user '{uname}' and their Motherboard HWID."
    else:
        return {"ok": False, "message": f"Unknown action '{act}'."}

    log_event(db, f"{actor} action [{act}] on '{uname}': {msg}")
    if uname in db.get("users", {}):
        log_user_event(db, uname, f"{actor} [{act}]: {msg}")
    save_db(db)
    return {"ok": True, "username": uname, "action": act, "message": msg, **extra}


def admin_unban_hwid(db: dict, hwid: str, actor: str = "Admin") -> dict:
    norm_hwid = (hwid or "").strip().upper()
    if not norm_hwid:
        return {"ok": False, "message": "Enter a valid HWID."}
    found = norm_hwid in db.get("banned_hwids", {})
    if found:
        del db["banned_hwids"][norm_hwid]
    unbanned_users = []
    for uname, u in db.get("users", {}).items():
        if (u.get("hwid") or "").strip().upper() == norm_hwid:
            u["banned"] = False
            u["ban_reason"] = ""
            unbanned_users.append(uname)
            found = True
    if not found:
        return {"ok": False, "message": f"No banned user or HWID matched '{norm_hwid}'."}
    log_event(db, f"{actor} unbanned HWID {norm_hwid}")
    save_db(db)
    return {"ok": True, "hwid": norm_hwid, "users": unbanned_users, "message": f"Unbanned HWID {norm_hwid}."}


def admin_build_user_profile(db: dict, target: str) -> dict:
    uname = (target or "").strip().lower()
    u = db.get("users", {}).get(uname)
    if not u:
        return {}
    redeemed_keys = [
        admin_format_key_info(db, v)
        for v in reversed(list(db.get("keys", {}).values()))
        if (v.get("used_by") or "").strip().lower() == uname
    ]
    return {
        "username": u.get("username", uname),
        "banned": bool(u.get("banned")),
        "ban_reason": u.get("ban_reason", ""),
        "hwid": u.get("hwid", ""),
        "mobo": u.get("mobo", "Motherboard SMBIOS"),
        "ip": u.get("ip", "Unknown"),
        "created_at": int(u.get("created_at") or 0),
        "created_at_str": fmt_time(int(u.get("created_at") or 0)),
        "last_login": int(u.get("last_login") or 0),
        "last_login_str": fmt_time(int(u.get("last_login") or 0)),
        "password_plain": u.get("password_plain", ""),
        "products": get_user_licensed_products(db, u, uname),
        "redeemed_keys": redeemed_keys,
        "logs": u.get("logs", [])[:20],
    }


class MarsRequestHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def get_client_ip(self) -> str:
        cf_ip = self.headers.get("Cf-Connecting-Ip")
        if cf_ip:
            return cf_ip.strip()
        xff = self.headers.get("X-Forwarded-For")
        if xff:
            return xff.split(",")[0].strip()
        return self.client_address[0]

    def is_local_admin_request(self) -> bool:
        if self.headers.get("Cf-Connecting-Ip") or self.headers.get("Cf-Ray") or self.headers.get("X-Forwarded-For"):
            return False
        return self.client_address[0] in ("127.0.0.1", "::1")

    def send_json(self, data: dict, status: int = 200):
        raw = json.dumps(data).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(raw)

    def send_html(self, html: str, status: int = 200):
        raw = html.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(raw)

    def read_body_params(self) -> dict:
        length = int(self.headers.get("Content-Length", "0"))
        if length <= 0:
            return {}
        raw = self.rfile.read(length).decode("utf-8", errors="replace")
        if raw.startswith("{"):
            try:
                return json.loads(raw)
            except Exception:
                return {}
        parsed = parse_qs(raw)
        return {k: v[0] for k, v in parsed.items()}

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path
        qs = {k: v[0] for k, v in parse_qs(parsed.query).items()}
        db = load_db()

        # 1. Server Status & Instant Ban Check
        if path == "/api/status":
            hwid = qs.get("hwid", "").strip().upper()
            if hwid and hwid in db.get("banned_hwids", {}):
                reason = db["banned_hwids"][hwid]
                return self.send_json({
                    "ok": False,
                    "mars_server": True,
                    "banned": True,
                    "message": f"HWID BANNED: {reason}"
                })
            rel = get_loader_release_info(db)
            return self.send_json({
                "ok": True,
                "mars_server": True,
                "banned": False,
                "loader_version": rel["version"],
                "loader_sha256": rel["sha256"],
                "loader_size": rel["size"],
            })

        if path == "/api/loader/version":
            rel = get_loader_release_info(db)
            return self.send_json({"ok": True, **rel})

        if path == "/api/loader/download":
            hwid = qs.get("hwid", "").strip().upper()
            if hwid and hwid in db.get("banned_hwids", {}):
                return self.send_json({"ok": False, "banned": True, "message": "HWID is banned."}, 403)
            exe_path = os.path.join(BASE_DIR, "MARSLoader.exe")
            if not os.path.exists(exe_path):
                return self.send_json({"ok": False, "message": "Loader binary missing on server."}, 404)
            try:
                with open(exe_path, "rb") as ef:
                    exe_bytes = ef.read()
            except Exception:
                return self.send_json({"ok": False, "message": "Loader binary temporarily busy."}, 503)
            if len(exe_bytes) <= 65536 or exe_bytes[:2] != b"MZ":
                return self.send_json({"ok": False, "message": "Loader binary unavailable or rebuilding."}, 503)
            rel = get_loader_release_info(db)
            sha = hashlib.sha256(exe_bytes).hexdigest()
            cur_ver = qs.get("cur", "").strip()
            ver_desc = f"v{cur_ver} -> v{rel['version']}" if cur_ver else f"v{rel['version']}"
            with _DB_LOCK:
                db = load_db()
                log_event(db, f"Loader auto-update served ({ver_desc}) to {self.get_client_ip()} [{hwid or 'unknown HWID'}]")
                save_db(db)
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(exe_bytes)))
            self.send_header("Content-Disposition", 'attachment; filename="MARSLoader.exe"')
            self.send_header("X-Loader-Version", rel["version"])
            self.send_header("X-Loader-Sha256", sha)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(exe_bytes)
            return

        # 2. Live Heartbeat (Polled every ~1.5s while Loader is open for INSTANT Ban / Delete / Sub sync!)
        if path == "/api/heartbeat":
            username = qs.get("username", "").strip().lower()
            hwid     = qs.get("hwid", "").strip().upper()

            if hwid and hwid in db.get("banned_hwids", {}):
                return self.send_json({
                    "ok": False,
                    "banned": True,
                    "message": f"HWID BANNED: {db['banned_hwids'][hwid]}"
                })

            if username:
                user = db.get("users", {}).get(username)
                if not user:
                    return self.send_json({
                        "ok": False,
                        "deleted": True,
                        "message": "Your account was deleted by the Administrator."
                    })
                if user.get("banned"):
                    reason = user.get("ban_reason") or "Banned by Administrator"
                    return self.send_json({
                        "ok": False,
                        "banned": True,
                        "message": f"ACCOUNT BANNED: {reason}"
                    })
                if user.get("hwid") and user["hwid"] != hwid:
                    return self.send_json({
                        "ok": False,
                        "deleted": True,
                        "message": "HWID mismatch detected on active session."
                    })
                return self.send_json({
                    "ok": True,
                    "banned": False,
                    "deleted": False,
                    "products": get_user_licensed_products(db, user)
                })

            return self.send_json({"ok": True, "banned": False})

        # 2.5. Verify Active License & Key Before Injection
        if path == "/api/verify_inject":
            username = qs.get("username", "").strip().lower()
            hwid     = qs.get("hwid", "").strip().upper()
            prod_id  = qs.get("product", "RON").strip().upper()

            if hwid in db.get("banned_hwids", {}):
                return self.send_json({"ok": False, "message": "HWID is banned."}, 403)

            user = db.get("users", {}).get(username)
            if not user or user.get("banned"):
                return self.send_json({"ok": False, "message": "Account banned or invalid."}, 403)
            if user.get("hwid") and user["hwid"] != hwid:
                return self.send_json({"ok": False, "message": "HWID mismatch."}, 403)

            exp = user.get("subscriptions", {}).get(prod_id, 0)
            if exp <= now_ts() or not user_has_valid_key(db, username, prod_id):
                return self.send_json({
                    "ok": False,
                    "message": "License key is deleted, invalid, or expired.",
                    "products": get_user_licensed_products(db, user, username)
                }, 403)

            return self.send_json({"ok": True, "message": "License verified."})

        # 3. Stream Game Payload DLL
        if path == "/api/payload":
            username = qs.get("username", "").strip().lower()
            hwid     = qs.get("hwid", "").strip().upper()
            prod_id  = qs.get("product", "RON").strip().upper()

            if hwid in db.get("banned_hwids", {}):
                return self.send_json({"ok": False, "message": "HWID is banned."}, 403)

            user = db.get("users", {}).get(username)
            if not user or user.get("banned"):
                return self.send_json({"ok": False, "message": "Account banned or invalid."}, 403)
            if user.get("hwid") and user["hwid"] != hwid:
                return self.send_json({"ok": False, "message": "HWID mismatch."}, 403)

            exp = user.get("subscriptions", {}).get(prod_id, 0)
            if exp <= now_ts() or not user_has_valid_key(db, username, prod_id):
                return self.send_json({"ok": False, "message": "No active license for this game."}, 403)

            prod = db.get("products", {}).get(prod_id)
            if not prod:
                return self.send_json({"ok": False, "message": "Product not found."}, 404)

            dll_rel = prod.get("dll_file", "MARS_RoN.dll")
            dll_base = os.path.basename(dll_rel)
            dll_candidates = [
                os.path.join(BASE_DIR, "build", "dlls", dll_base),
                os.path.join(BASE_DIR, "dlls", dll_base),
                os.path.join(BASE_DIR, dll_rel),
                os.path.join(SERVER_DIR, dll_rel),
            ]
            dll_path = next((p for p in dll_candidates if os.path.exists(p)), dll_candidates[0])
            if not os.path.exists(dll_path):
                return self.send_json({"ok": False, "message": "Module binary missing on server."}, 404)

            with open(dll_path, "rb") as f:
                dll_bytes = f.read()

            with _DB_LOCK:
                db = load_db()
                log_user_event(db, username, f"Injected {prod['name']} ({len(dll_bytes)} bytes) [{hwid}]")
                save_db(db)

            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(dll_bytes)))
            self.end_headers()
            self.wfile.write(dll_bytes)
            return

        # 4. Owner Admin Web Dashboard (Localhost Only)
        if path in ("/", "/admin"):
            if not self.is_local_admin_request():
                return self.send_json({"ok": False, "message": "Admin panel is local-only."}, 403)
            return self.render_admin_dashboard(db, qs.get("msg", ""), qs.get("user", "").strip().lower())

        self.send_json({"ok": False, "message": "Not found"}, 404)

    def do_POST(self):
        parsed = urlparse(self.path)
        path = parsed.path
        params = self.read_body_params()
        with _DB_LOCK:
            return self._handle_post_locked(path, params)

    def _handle_post_locked(self, path: str, params: dict):
        db = load_db()

        # ---------------- API: Anti-Debug / Security Ban Report ----------------
        if path == "/api/ban_report":
            username = params.get("username", "").strip().lower()
            hwid     = params.get("hwid", "").strip().upper()
            reason   = params.get("reason", "Debugger / Reverse Engineering Tool Detected").strip()

            if hwid:
                db.setdefault("banned_hwids", {})[hwid] = reason
            if username and username in db.get("users", {}):
                db["users"][username]["banned"] = True
                db["users"][username]["ban_reason"] = reason

            log_event(db, f"[AUTO-BAN] user='{username or 'unauthenticated'}' HWID='{hwid}' Reason='{reason}'")
            if username:
                log_user_event(db, username, f"Auto-banned: {reason} [{hwid}]")
            save_db(db)
            return self.send_json({
                "ok": True,
                "banned": True,
                "message": f"ACCOUNT & HWID BANNED: {reason}"
            })

        # ---------------- API: Register Account (STRICT 1 ACCOUNT PER MOTHERBOARD HWID!) ----------------
        if path == "/api/register":
            username = params.get("username", "").strip().lower()
            password = params.get("password", "").strip()
            hwid     = params.get("hwid", "").strip().upper()
            mobo     = params.get("mobo", "Motherboard SMBIOS").strip()

            if not username or len(username) < 2 or not password or not hwid:
                return self.send_json({"ok": False, "message": "Enter a valid username and password."})

            if hwid in db.get("banned_hwids", {}):
                reason = db["banned_hwids"][hwid]
                return self.send_json({"ok": False, "banned": True, "message": f"HWID BANNED: {reason}"})

            if username in db.get("users", {}):
                return self.send_json({"ok": False, "message": "Username already exists. Click SIGN IN instead."})

            # STRICT CHECK: Does this Motherboard HWID already belong to an existing account?
            for existing_user, udata in db.get("users", {}).items():
                if udata.get("hwid") == hwid:
                    log_event(db, f"Blocked duplicate account creation from HWID {hwid} (already bound to '{existing_user}')")
                    save_db(db)
                    return self.send_json({
                        "ok": False,
                        "message": f"HWID already registered! Tied to username: {existing_user}"
                    })

            db.setdefault("users", {})[username] = {
                "username": username,
                "password_hash": hash_pw(password),
                "password_plain": password,
                "hwid": hwid,
                "mobo": mobo,
                "banned": False,
                "ban_reason": "",
                "created_at": now_ts(),
                "last_login": now_ts(),
                "ip": self.get_client_ip(),
                "subscriptions": {},
                "logs": []
            }
            log_event(db, f"User '{username}' created account.")
            log_user_event(db, username, f"Account created (HWID: {hwid}, Mobo: {mobo})")
            save_db(db)

            user = db["users"][username]
            return self.send_json({
                "ok": True,
                "message": "Account created and locked to your Motherboard!",
                "username": username,
                "hwid": user["hwid"],
                "products": get_user_licensed_products(db, user)
            })

        # ---------------- API: Login (Checks Password + Motherboard HWID + Ban) ----------------
        if path == "/api/login":
            username = params.get("username", "").strip().lower()
            password = params.get("password", "").strip()
            hwid     = params.get("hwid", "").strip().upper()
            mobo     = params.get("mobo", "").strip()

            if hwid in db.get("banned_hwids", {}):
                reason = db["banned_hwids"][hwid]
                return self.send_json({"ok": False, "banned": True, "message": f"HWID BANNED: {reason}"})

            user = db.get("users", {}).get(username)
            if not user:
                return self.send_json({"ok": False, "message": "Account not found. Click CREATE ACCOUNT first."})

            if user.get("banned"):
                reason = user.get("ban_reason") or "Security violation"
                return self.send_json({"ok": False, "banned": True, "message": f"ACCOUNT BANNED: {reason}"})

            if user.get("password_hash") != hash_pw(password):
                return self.send_json({"ok": False, "message": "Incorrect password."})
            user["password_plain"] = password

            # If admin reset the user's HWID, check that the new HWID isn't already bound to someone else, then bind it
            if not user.get("hwid"):
                for other_name, other_u in db.get("users", {}).items():
                    if other_name != username and other_u.get("hwid") == hwid:
                        return self.send_json({
                            "ok": False,
                            "message": f"This motherboard is already bound to '{other_name}'."
                        })
                user["hwid"] = hwid
                if mobo:
                    user["mobo"] = mobo
                log_user_event(db, username, f"Re-bound Motherboard HWID to {hwid} ({mobo})")
            elif user["hwid"] != hwid:
                log_user_event(db, username, f"Blocked login: HWID mismatch (Account={user['hwid']}, Attempt={hwid})")
                save_db(db)
                return self.send_json({
                    "ok": False,
                    "message": f"HWID MISMATCH! Account is locked to another motherboard ({user['hwid']})."
                })

            if mobo:
                user["mobo"] = mobo
            user["last_login"] = now_ts()
            user["ip"] = self.get_client_ip()
            log_user_event(db, username, f"Signed in (HWID {hwid})")
            save_db(db)

            return self.send_json({
                "ok": True,
                "message": "Signed in successfully",
                "username": user["username"],
                "hwid": user["hwid"],
                "products": get_user_licensed_products(db, user)
            })

        # ---------------- API: Redeem License Key ----------------
        if path == "/api/redeem":
            username = params.get("username", "").strip().lower()
            hwid     = params.get("hwid", "").strip().upper()
            key_str  = params.get("key", "").strip().upper()

            user = db.get("users", {}).get(username)
            if not user or user.get("banned") or hwid in db.get("banned_hwids", {}):
                return self.send_json({"ok": False, "message": "Account or HWID is banned."})
            if user.get("hwid") != hwid:
                return self.send_json({"ok": False, "message": "HWID mismatch."})

            kobj = db.get("keys", {}).get(key_str)
            if not kobj:
                return self.send_json({"ok": False, "message": "Invalid or deleted license key."})
            if kobj.get("used_by"):
                return self.send_json({"ok": False, "message": f"Key already redeemed by {kobj['used_by']}."})

            prod_id = kobj["product_id"]
            dur_sec = int(kobj["duration_sec"])
            now = now_ts()
            cur_exp = user.setdefault("subscriptions", {}).get(prod_id, 0)
            base_time = max(now, cur_exp)
            new_exp = base_time + dur_sec
            user["subscriptions"][prod_id] = new_exp

            kobj["used_by"] = username
            kobj["used_at"] = now
            prod_name = db.get("products", {}).get(prod_id, {}).get("name", prod_id)
            log_event(db, f"User '{username}' redeemed {key_str} ({prod_name}).")
            log_user_event(db, username, f"Redeemed key {key_str} ({kobj.get('label')}) -> {prod_name}")
            save_db(db)

            return self.send_json({
                "ok": True,
                "message": f"Activated {prod_name} ({kobj.get('label')})!",
                "products": get_user_licensed_products(db, user)
            })

        # ---------------- ADMIN PANEL ACTIONS (Localhost Only) ----------------
        if path.startswith("/api/admin/") and not self.is_local_admin_request():
            return self.send_json({"ok": False, "message": "Admin actions are local-only."}, 403)

        if path == "/api/admin/generate_key":
            res = admin_generate_keys(db, params.get("product_id", "RON"), params.get("duration", "7D"), params.get("count", 1), actor="Admin")
            return self.redirect_admin(res["message"])

        if path == "/api/admin/delete_key":
            res = admin_delete_key(db, params.get("key", ""), actor="Admin")
            return self.redirect_admin(res["message"])

        if path == "/api/admin/revoke_user_key":
            target = params.get("target", "").strip().lower()
            res = admin_revoke_user_key(db, target, params.get("key", ""), actor="Admin")
            return self.redirect_admin(res["message"], target if target in db.get("users", {}) else "")

        if path == "/api/admin/user_action":
            target = params.get("target", "").strip().lower()
            action = params.get("action", "").strip().lower()
            stay_user = params.get("stay", "").strip() == "1"
            res = admin_user_action(
                db,
                target,
                action,
                reason=params.get("reason", ""),
                new_password=params.get("new_password", ""),
                actor="Admin",
            )
            if action == "delete_user" and res.get("ok"):
                stay_user = False
            msg = res.get("message", "Action failed")
            if res.get("ok") and action == "reset_password" and res.get("new_password"):
                msg = f"Reset password for '{target}' -> {res['new_password']}"
            return self.redirect_admin(msg, target if stay_user else "")

        if path == "/api/admin/unban_hwid":
            res = admin_unban_hwid(db, params.get("hwid", ""), actor="Admin")
            return self.redirect_admin(res["message"])

        if path == "/api/admin/add_product":
            pid   = params.get("id", "").strip().upper()
            name  = params.get("name", "").strip()
            proc  = params.get("process", "").strip()
            stamp = params.get("pe_stamp", "0x00000000").strip()
            size  = params.get("pe_size", "0x00000000").strip()
            dll   = params.get("dll_file", "").strip()
            if pid and name:
                db.setdefault("products", {})[pid] = {
                    "id": pid,
                    "name": name,
                    "process": proc or f"{pid}.exe",
                    "pe_stamp": stamp,
                    "pe_size": size,
                    "dll_file": dll or f"MARS_{pid}.dll",
                    "status": "Operational",
                    "driver_mode": "UserMode (Ring 3)"
                }
                log_event(db, f"Admin added new game product: {name} ({pid})")
                save_db(db)
            return self.redirect_admin(f"Added product {name} ({pid})")

        self.send_json({"ok": False, "message": "Unknown endpoint"}, 404)

    def redirect_admin(self, msg: str, user: str = ""):
        from urllib.parse import quote
        loc = f"/admin?msg={quote(msg)}"
        if user:
            loc += f"&user={quote(user)}"
        self.send_response(303)
        self.send_header("Location", loc)
        self.end_headers()

    def render_admin_dashboard(self, db: dict, flash_msg: str, selected_user: str = ""):
        loader_rel = get_loader_release_info(db)
        prod_opts = "".join(
            f'<option value="{p["id"]}">{p["name"]} ({p["id"]})</option>'
            for p in db.get("products", {}).values()
        )

        # License Keys Table with Delete Button
        key_rows = ""
        for k, v in reversed(list(db.get("keys", {}).items())):
            status_badge = (
                f'<span style="color:#f43f5e">Redeemed by <b>{v["used_by"]}</b></span>'
                if v.get("used_by")
                else '<span style="color:#10b981;font-weight:bold">AVAILABLE</span>'
            )
            key_rows += f"""
            <tr>
              <td style="font-family:Consolas,monospace;color:#22d3ee;font-weight:bold">{v['key']}</td>
              <td>{v['product_id']}</td>
              <td>{v.get('label','')}</td>
              <td>{status_badge}</td>
              <td>
                <form method="POST" action="/api/admin/delete_key" style="margin:0">
                  <input type="hidden" name="key" value="{v['key']}"/>
                  <button class="btn-sm btn-red">Delete Key</button>
                </form>
              </td>
            </tr>"""

        # Users Table (Clean summary: click a user to inspect HWID, Password, Redeemed Keys & Logs)
        user_rows = ""
        for uname, u in db.get("users", {}).items():
            subs_list = get_user_licensed_products(db, u, uname)
            subs_str = ", ".join(f"{s['name']} ({s['remaining']})" for s in subs_list) or '<span style="color:#64748b">None</span>'
            status_html = (
                '<span style="color:#f43f5e;font-weight:bold">BANNED</span>'
                if u.get("banned")
                else '<span style="color:#10b981;font-weight:bold">ACTIVE</span>'
            )
            e_uname = html_escape(uname)
            user_rows += f"""
            <tr>
              <td><a href="/admin?user={e_uname}" style="color:#22d3ee;font-weight:bold;text-decoration:none">{e_uname}</a></td>
              <td>{status_html}</td>
              <td>{subs_str}</td>
              <td><a class="btn-sm" href="/admin?user={e_uname}" style="text-decoration:none;display:inline-block">Inspect</a></td>
            </tr>"""

        # User Inspector Modal (when ?user=<uname> is selected)
        user_modal_html = ""
        if selected_user and selected_user in db.get("users", {}):
            su = db["users"][selected_user]
            e_su = html_escape(selected_user)
            su_pw = html_escape(su.get("password_plain") or "(login once to capture)")
            su_hwid = html_escape(su.get("hwid") or "(Reset - Unbound)")
            su_mobo = html_escape(su.get("mobo") or "Motherboard SMBIOS")
            su_ip = html_escape(su.get("ip") or "Unknown")
            su_created = fmt_time(su.get("created_at", 0)) if su.get("created_at") else "Unknown"
            su_last = fmt_time(su.get("last_login", 0)) if su.get("last_login") else "Unknown"
            su_status = (
                f'<span style="color:#f43f5e;font-weight:bold">BANNED ({html_escape(su.get("ban_reason", ""))})</span>'
                if su.get("banned")
                else '<span style="color:#10b981;font-weight:bold">ACTIVE</span>'
            )

            # Redeemed keys for this user (with individual Revoke Key buttons)
            su_key_rows = ""
            for k, v in reversed(list(db.get("keys", {}).items())):
                if (v.get("used_by") or "").strip().lower() != selected_user:
                    continue
                pid = (v.get("product_id") or "").strip().upper()
                pname = db.get("products", {}).get(pid, {}).get("name", pid)
                exp_ts = su.get("subscriptions", {}).get(pid, 0)
                rem_str = fmt_remaining(exp_ts) if exp_ts > now_ts() else "Expired"
                ek = html_escape(v["key"])
                su_key_rows += f"""
                <tr>
                  <td style="font-family:Consolas,monospace;color:#22d3ee;font-weight:bold">{ek}</td>
                  <td>{html_escape(pname)}</td>
                  <td>{html_escape(v.get('label', ''))}</td>
                  <td>{rem_str}</td>
                  <td>
                    <form method="POST" action="/api/admin/revoke_user_key" style="margin:0">
                      <input type="hidden" name="target" value="{e_su}"/>
                      <input type="hidden" name="key" value="{ek}"/>
                      <button class="btn-sm btn-red">Revoke Key</button>
                    </form>
                  </td>
                </tr>"""

            su_logs_html = "".join(
                f'<div style="padding:5px 0;border-bottom:1px solid #1a2234"><span style="color:#64748b">[{html_escape(l["time"])}]</span> {html_escape(l["event"])}</div>'
                for l in su.get("logs", [])[:50]
            ) or '<div style="color:#64748b;padding:8px 0">No user activity recorded yet.</div>'

            user_modal_html = f"""
            <div class="modal-backdrop">
              <div class="modal-card">
                <div style="display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid #1e293b;padding-bottom:14px;margin-bottom:16px">
                  <div>
                    <div style="font-size:11px;color:#94a3b8;text-transform:uppercase;letter-spacing:2px">User Inspector</div>
                    <h2 style="margin:4px 0 0 0;color:#22d3ee">{e_su} &nbsp; {su_status}</h2>
                  </div>
                  <a href="/admin" class="btn-sm" style="text-decoration:none;font-weight:bold">✕ Close</a>
                </div>

                <div class="info-grid">
                  <div class="info-box"><div class="info-lbl">Password</div><div class="info-val" style="font-family:Consolas,monospace">{su_pw}</div></div>
                  <div class="info-box"><div class="info-lbl">Motherboard HWID</div><div class="info-val" style="font-family:Consolas,monospace">{su_hwid}</div></div>
                  <div class="info-box"><div class="info-lbl">Motherboard Model</div><div class="info-val">{su_mobo}</div></div>
                  <div class="info-box"><div class="info-lbl">Last Login / IP</div><div class="info-val">{su_last} · {su_ip}</div></div>
                </div>

                <div style="margin:18px 0">
                  <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:8px">
                    <h3 style="margin:0;font-size:15px">🔑 Redeemed Keys & Subscriptions</h3>
                    <span style="font-size:12px;color:#64748b">Created: {su_created}</span>
                  </div>
                  <table>
                    <thead><tr><th>Key</th><th>Game</th><th>Duration</th><th>Remaining</th><th>Action</th></tr></thead>
                    <tbody>{su_key_rows or '<tr><td colspan="5" style="color:#64748b">No redeemed keys for this user.</td></tr>'}</tbody>
                  </table>
                </div>

                <div style="display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:16px 0;padding:12px;background:#070a10;border:1px solid #192234;border-radius:10px">
                  <form method="POST" action="/api/admin/user_action" style="margin:0">
                    <input type="hidden" name="target" value="{e_su}"/>
                    <input type="hidden" name="action" value="reset_hwid"/>
                    <input type="hidden" name="stay" value="1"/>
                    <button class="btn-sm">Reset HWID</button>
                  </form>
                  <form method="POST" action="/api/admin/user_action" style="margin:0;display:flex;gap:6px;align-items:center">
                    <input type="hidden" name="target" value="{e_su}"/>
                    <input type="hidden" name="action" value="reset_password"/>
                    <input type="hidden" name="stay" value="1"/>
                    <input type="text" name="new_password" placeholder="New pass (blank=auto)" style="width:155px;margin:0;padding:5px 8px;font-size:12px"/>
                    <button class="btn-sm">Reset Password</button>
                  </form>
                  <form method="POST" action="/api/admin/user_action" style="margin:0">
                    <input type="hidden" name="target" value="{e_su}"/>
                    <input type="hidden" name="action" value="clear_subs"/>
                    <input type="hidden" name="stay" value="1"/>
                    <button class="btn-sm btn-red">Revoke All Keys</button>
                  </form>
                  <form method="POST" action="/api/admin/user_action" style="margin:0">
                    <input type="hidden" name="target" value="{e_su}"/>
                    <input type="hidden" name="action" value="{'unban' if su.get('banned') else 'ban'}"/>
                    <input type="hidden" name="stay" value="1"/>
                    <button class="btn-sm {'btn-green' if su.get('banned') else 'btn-red'}">{'Unban User' if su.get('banned') else 'Instant Ban'}</button>
                  </form>
                  <form method="POST" action="/api/admin/user_action" style="margin:0;margin-left:auto">
                    <input type="hidden" name="target" value="{e_su}"/>
                    <input type="hidden" name="action" value="delete_user"/>
                    <button class="btn-sm btn-red">Delete User</button>
                  </form>
                </div>

                <div>
                  <h3 style="margin:0 0 8px 0;font-size:15px">📜 User Activity Log ({e_su})</h3>
                  <div style="font-family:Consolas,monospace;font-size:12px;max-height:200px;overflow-y:auto;background:#070a10;border:1px solid #192234;border-radius:10px;padding:10px 12px">{su_logs_html}</div>
                </div>
              </div>
            </div>"""

        banned_rows = ""
        for bhwid, breason in db.get("banned_hwids", {}).items():
            banned_rows += f"""
            <tr>
              <td style="font-family:Consolas,monospace;color:#f43f5e;font-weight:bold">{bhwid}</td>
              <td>{breason}</td>
              <td>
                <form method="POST" action="/api/admin/unban_hwid" style="margin:0">
                  <input type="hidden" name="hwid" value="{bhwid}"/>
                  <button class="btn-sm btn-green">Unban HWID</button>
                </form>
              </td>
            </tr>"""

        log_items = "".join(
            f'<div style="padding:5px 0;border-bottom:1px solid #1a2234"><span style="color:#64748b">[{l["time"]}]</span> {l["event"]}</div>'
            for l in db.get("security_logs", [])[:30]
        )

        flash_banner = (
            f'<div style="background:#064e3b;border:1px solid #10b981;color:#a7f3d0;padding:12px 16px;border-radius:10px;margin-bottom:18px;font-weight:bold">✓ {flash_msg}</div>'
            if flash_msg else ""
        )

        html = f"""<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8"/>
  <title>MARS Owner Control Panel</title>
  <style>
    body {{ background:#07090e; color:#e2e8f0; font-family:'Segoe UI',sans-serif; margin:0; padding:28px; }}
    .wrap {{ max-width:1520px; margin:0 auto; }}
    .header {{ display:flex; justify-content:space-between; align-items:center; background:#0d121d; border:1px solid #1e293b; padding:18px 24px; border-radius:14px; margin-bottom:20px; }}
    .grid {{ display:grid; grid-template-columns: 300px 1fr; gap:20px; }}
    .card {{ background:#0d121d; border:1px solid #1e293b; border-radius:14px; padding:20px; margin-bottom:20px; overflow-x:auto; }}
    h2, h3 {{ margin-top:0; color:#fff; }}
    input, select {{ width:100%; box-sizing:border-box; padding:9px 12px; border-radius:8px; border:1px solid #26334d; background:#070a10; color:#fff; margin-bottom:12px; }}
    .btn {{ width:100%; padding:10px; border-radius:8px; border:none; background:#22d3ee; color:#041019; font-weight:bold; cursor:pointer; }}
    .btn-sm {{ padding:6px 10px; border-radius:6px; border:1px solid #2d3c59; background:#161f30; color:#e2e8f0; cursor:pointer; font-size:12px; white-space:nowrap; }}
    .btn-red {{ background:#4c0519; border-color:#e11d48; color:#fda4af; }}
    .btn-green {{ background:#064e3b; border-color:#10b981; color:#6ee7b7; }}
    table {{ width:100%; border-collapse:collapse; font-size:13px; }}
    th, td {{ text-align:left; padding:10px 10px; border-bottom:1px solid #192234; }}
    th {{ color:#94a3b8; font-size:11px; text-transform:uppercase; white-space:nowrap; }}
    .modal-backdrop {{ position:fixed; inset:0; background:rgba(3,6,14,0.82); backdrop-filter:blur(6px); display:flex; align-items:center; justify-content:center; padding:24px; z-index:99; }}
    .modal-card {{ width:100%; max-width:860px; max-height:90vh; overflow-y:auto; background:#0d121d; border:1px solid #26334d; border-radius:16px; padding:24px; box-shadow:0 24px 60px rgba(0,0,0,0.65); }}
    .info-grid {{ display:grid; grid-template-columns:repeat(2,minmax(0,1fr)); gap:12px; }}
    .info-box {{ background:#070a10; border:1px solid #192234; border-radius:10px; padding:10px 14px; }}
    .info-lbl {{ font-size:11px; color:#64748b; text-transform:uppercase; margin-bottom:4px; }}
    .info-val {{ font-size:13px; color:#f1f5f9; word-break:break-all; }}
  </style>
</head>
<body>
  <div class="wrap">
    <div class="header">
      <div>
        <div style="letter-spacing:5px;font-weight:bold;color:#22d3ee;font-size:20px">M A R S // OWNER ADMIN PANEL</div>
      </div>
      <div style="display:flex;gap:10px;align-items:center">
        <div style="font-family:Consolas,monospace;font-size:13px;color:#38bdf8;background:#082f49;padding:8px 14px;border-radius:99px;border:1px solid #0284c7">
          LOADER v{html_escape(loader_rel["version"])}
        </div>
        <div style="font-family:Consolas,monospace;font-size:13px;color:#10b981;background:#052e16;padding:8px 14px;border-radius:99px;border:1px solid #10b981">
          ● SERVER ONLINE (PORT {PORT})
        </div>
      </div>
    </div>

    {flash_banner}

    <div class="grid">
      <div>
        <div class="card">
          <h3>🔑 Generate License Key</h3>
          <form method="POST" action="/api/admin/generate_key">
            <label style="font-size:12px;color:#94a3b8">Select Game Product</label>
            <select name="product_id">{prod_opts}</select>
            <label style="font-size:12px;color:#94a3b8">Subscription Duration</label>
            <select name="duration">
              <option value="1D">1 Day (24 Hours)</option>
              <option value="7D" selected>7 Days (1 Week)</option>
              <option value="30D">30 Days (1 Month)</option>
              <option value="LIFE">Lifetime (999 Days)</option>
            </select>
            <button type="submit" class="btn">+ GENERATE KEY</button>
          </form>
        </div>
      </div>

      <div>
        <div class="card">
          <h3>👥 Users ({len(db.get('users',{}))})</h3>
          <table>
            <thead><tr><th>User</th><th>Status</th><th>Active Subs</th><th>Manage</th></tr></thead>
            <tbody>{user_rows or '<tr><td colspan="4" style="color:#64748b">No users registered yet.</td></tr>'}</tbody>
          </table>
        </div>

        <div class="card">
          <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:12px">
            <h3 style="margin:0">🎫 License Keys ({len(db.get('keys',{}))})</h3>
            <div style="display:flex;gap:8px">
              <form method="POST" action="/api/admin/delete_key" style="margin:0">
                <input type="hidden" name="key" value="__ALL_USED__"/>
                <button class="btn-sm">Delete All Redeemed Keys</button>
              </form>
              <form method="POST" action="/api/admin/delete_key" style="margin:0">
                <input type="hidden" name="key" value="__ALL__"/>
                <button class="btn-sm btn-red">Delete ALL Keys</button>
              </form>
            </div>
          </div>
          <table>
            <thead><tr><th>Key</th><th>Game</th><th>Duration</th><th>Status</th><th>Action</th></tr></thead>
            <tbody>{key_rows or '<tr><td colspan="5" style="color:#64748b">No keys available. Generate one on the left!</td></tr>'}</tbody>
          </table>
        </div>

        <div class="card">
          <h3>🚨 Banned HWIDs ({len(db.get('banned_hwids',{}))})</h3>
          <table>
            <thead><tr><th>Banned HWID</th><th>Reason</th><th>Action</th></tr></thead>
            <tbody>{banned_rows or '<tr><td colspan="3" style="color:#64748b">No banned HWIDs currently.</td></tr>'}</tbody>
          </table>
        </div>

        <div class="card">
          <h3>📜 Activity Log</h3>
          <div style="font-family:Consolas,monospace;font-size:12px;max-height:200px;overflow-y:auto">{log_items}</div>
        </div>
      </div>
    </div>
  </div>
  {user_modal_html}
</body>
</html>"""
        self.send_html(html)


if __name__ == "__main__":
    import subprocess
    try:
        subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             f"Get-NetTCPConnection -LocalPort {PORT} -State Listen -ErrorAction SilentlyContinue | Where-Object {{ $_.OwningProcess -ne {os.getpid()} }} | ForEach-Object {{ Stop-Process -Id $_.OwningProcess -Force -ErrorAction SilentlyContinue }}"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=4
        )
        time.sleep(0.3)
    except Exception:
        pass
    db = load_db()
    print("=" * 68)
    print(f"  M A R S   L I C E N S I N G   &   S E C U R I T Y   S E R V E R")
    print("=" * 68)
    print(f"  [*] Loader API Endpoint : http://127.0.0.1:{PORT}")
    print(f"  [*] Owner Admin Panel   : http://127.0.0.1:{PORT}/admin")
    print("=" * 68)
    class ExclusiveThreadingHTTPServer(ThreadingHTTPServer):
        # Prevent Windows from silently double-binding port 17880 over an elevated existing server
        allow_reuse_address = (os.name != "nt")

    server = ExclusiveThreadingHTTPServer(("0.0.0.0", PORT), MarsRequestHandler)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
