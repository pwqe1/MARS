import json
import os
import re
import time
import urllib.request

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
CFG_PATH = os.path.join(BASE_DIR, "tunnel_config.json")
LOG_PATH = os.path.join(BASE_DIR, "cloudflared.log")


def main():
    if not os.path.exists(CFG_PATH):
        print("[TUNNEL] tunnel_config.json not found - skipping Gist publish.")
        return

    with open(CFG_PATH, "r", encoding="utf-8") as f:
        cfg = json.load(f)

    token = (cfg.get("github_token") or "").strip()
    gist_id = (cfg.get("gist_id") or "").strip()
    if not token or not gist_id or "PASTE_" in token or "PASTE_" in gist_id:
        print("[TUNNEL] Fill in github_token and gist_id in tunnel_config.json first.")
        return

    host = None
    pattern = re.compile(r"https://([a-zA-Z0-9-]+\.trycloudflare\.com)")
    for _ in range(40):
        if os.path.exists(LOG_PATH):
            try:
                with open(LOG_PATH, "r", encoding="utf-8", errors="ignore") as lf:
                    m = pattern.search(lf.read())
                    if m:
                        host = m.group(1)
                        break
            except Exception:
                pass
        time.sleep(0.5)

    if not host:
        print("[TUNNEL] Timed out waiting for trycloudflare.com URL in cloudflared.log.")
        return

    payload = json.dumps({
        "files": {
            "mars_tunnel.txt": {
                "content": host
            }
        }
    }).encode("utf-8")

    req = urllib.request.Request(
        f"https://api.github.com/gists/{gist_id}",
        data=payload,
        method="PATCH",
        headers={
            "Authorization": f"Bearer {token}",
            "Accept": "application/vnd.github+json",
            "User-Agent": "MARS-Server",
            "Content-Type": "application/json",
        },
    )
    try:
        with urllib.request.urlopen(req, timeout=10) as resp:
            if 200 <= resp.status < 300:
                print(f"[TUNNEL] Published live URL to Gist: https://{host}")
            else:
                print(f"[TUNNEL] GitHub Gist returned status {resp.status}")
    except Exception as e:
        print(f"[TUNNEL] Failed to update GitHub Gist: {e}")


if __name__ == "__main__":
    main()
