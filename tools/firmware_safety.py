"""Small conservative source tripwires. Run from the checkout root."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys

# BRICK01: mismatched flash geometry can overwrite the running or recovery slot.
OVERRIDE = "docs/firmware-layout-override.md"
LAYOUT = re.compile(r"partition|bootloader|boot_app0|sdkconfig|\.ld$|build_opt\.h$|boards\.txt", re.I)
SETTING = re.compile(r"AM1_APPLICATION_SLOT|applicationSlotBytes\s*=|ARDUINO_PARTITION_|PartitionScheme=|"
                     r"partition[s_].*\.bin|bootloader|CONFIG_BOOTLOADER|FlashSize=|--flash-size|"
                     r"build\.partitions|esp32:esp32@|--wrap=nvs_flash_init", re.I)

# BRICK02: destructive APIs must stay confined to reviewed recovery/credential sites.
ERASE = re.compile(r"\b(?:\w*flash\w*erase\w*|esp_partition_erase\w*|nvs_erase\w*|"
                   r"erase_flash|erase_region|erase_chip|sd\w*erase\w*|f_mkfs|\w*fat\w*format\w*|format|formatCard|eraseSector|"
                   r"erasePartition|eraseFlash|eraseAndFormat|eraseInstalledCard|eraseCard|"
                   r"(?:prefs?\w*|preferences\w*|journal|nvs\w*)\s*(?:\.|->)\s*(?:clear|remove))\s*\(", re.I)

# BRICK03: pin control flow, including return paths, not just call names.
# Each fingerprint covers the indicated definitions with whitespace/comments removed.
GUARDS = {
    "FirmwareRollback.cpp": ("verifyRollbackLater",),
    "FirmwareTrialRuntime.h": ("begin", "confirm", "rollBack", "service"),
    "FirmwareTrialBoot.h": (),
    "FirmwareUpdater.h": ("manifestValidationError", "acceptManifest", "completeRequest",
                          "verifyAndSelect", "finishTrialManifestCheck", "service"),
    "FirmwareSignature.h": (),
    "FirmwareImageDigestCheck.h": (),
    "FirmwareCryptoMbedTls.cpp": ("verifyP256Sha256",),
    "FirmwareInstaller.h": ("begin", "selectBootPartition"),
    "am1-firmware.ino": ("beginFirmwareTrial", "serviceFirmwareTrial"),
}
EXPECTED = {
    "FirmwareRollback.cpp": "5066d026d669160f1281",
    "FirmwareTrialRuntime.h": "b350b54aefde09adb38d",
    "FirmwareTrialBoot.h": "46ee2ed727f096e9a29b",
    "FirmwareUpdater.h": "a4da515bc5bfa93ce427",
    "FirmwareSignature.h": "7a202129db9b24af585d",
    "FirmwareImageDigestCheck.h": "2f647cd2f82529c24385",
    "FirmwareCryptoMbedTls.cpp": "67ce07e651781b5b1934",
    "FirmwareInstaller.h": "aa934bd904a631a49e39",
    "am1-firmware.ino": "40f75a40fde0cb8e1144",
}

# FLAG01: a second runtime or preprocessor path would escape release testing.
FLAG = re.compile(r"^\s*#\s*(?:if(?:n?def)?|elif)\b.*|^\s*#\s*define\s+\w+\s+(?:[01]|true|false)\b|"
                  r"\b\w*(?:feature_|feature_?flag|feature_?enabled|enable_|disable_|_enabled|_disabled|flag_)\w*\b|"
                  r"\b(?:constexpr\s+|static\s+|const\s+)+bool\s+\w+\s*=\s*(?:true|false)\b", re.I | re.M)

# RAM05: allocation churn here fragments the only heap usable by TLS.
NETWORK = re.compile(r"App|Device|Firmware|WiFi|LinkScheduler|Message|Receive|Group(?:Service|Protocol)|"
                     r".*(?:Network|Transport|Tls|Http|Ota|Updater|CheckIn)", re.I)
ALLOC = re.compile(r"\b(?:String|new|(?:heap_caps_|ps_)?(?:malloc|calloc|realloc))\b")

# OTA04: only finite parser loops are grandfathered. New waits must compare
# elapsed time in the condition. poll() itself has stall and overall deadlines.
LOOP = re.compile(r"\b(?:while|for)\s*\(|\bdo\s*\{")
TIMED = re.compile(r"\b(?:millis|micros|esp_timer_get_time)\(\)-\w+<(?:\w+)")
ACTIVATE = re.compile(r"\b(?:esp_ota_mark_app_\w+|esp_ota_set_boot_partition|Update\s*\.\s*end|"
                      r"selectBootPartition|verifyRollbackLater|verifyFirmwareReleaseSignature)\s*\(")


def git(*args):
    return subprocess.check_output(["git", *args], text=True)


def code(text):
    # Preserve newlines and ignore examples in comments and literals.
    return re.sub(r'''//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*' '''.strip(),
                  lambda m: " " if m[0].startswith("/") else '""', text, flags=re.S)


def compact(text):
    return re.sub(r"\s+", "", text)


def end(text, start, left, right):
    depth = 0
    for i in range(start, len(text)):
        depth += (text[i] == left) - (text[i] == right)
        if not depth:
            return i+1
    raise ValueError("unbalanced safety-critical code")


def fingerprint(path, text):
    parts = []
    for name in GUARDS[path]:
        match = re.search(r"\b" + name + r"\s*\([^;{}]*\)\s*\{", text)
        if not match:
            return "missing " + name
        parts.append(text[match.start():end(text, match.end()-1, "{", "}")])
    if path.endswith(".ino"):
        # Include callers and the early boot failure branch.
        for match in re.finditer(r"beginFirmwareTrial\(|serviceFirmwareTrial\(\{|firmwareUpdater\.service\(|esp_ota_mark_app_invalid", text):
            parts.append(compact(text[:match.start()])[-65:] + compact(text[match.start():])[:90])
    return sha256(compact("".join(parts) if parts else text).encode()).hexdigest()[:20]


def loops(text):
    for match in LOOP.finditer(text):
        start = match.end()-1
        stop = end(text, start, "(", ")") if text[start] == "(" else start
        body = stop + len(text[stop:]) - len(text[stop:].lstrip())
        last = end(text, body, "{", "}") if text[body:body+1] == "{" else text.find(";", body)+1
        yield compact(text[match.start():stop]), compact(text[body:last])


def violations(path, before, after):
    old, new = code(before), code(after)
    name = Path(path).name
    if path in GUARDS and fingerprint(path, new) != EXPECTED[path]:
        yield "BRICK03 rollback, trial or verification control flow changed"
    for var in re.findall(r"\bPreferences\s+([a-zA-Z_]\w*)", new):
        clear = rf"\b{var}\s*(?:\.|->)\s*(?:clear|remove)\s*\("
        if len(re.findall(clear, new)) > len(re.findall(clear, old)):
            yield "BRICK02 NVS erase"
    for pattern, message in [(ERASE, "BRICK02 destructive call"), (ACTIVATE, "BRICK03 boot or verification call"),
                             (FLAG, "FLAG01 conditional build or feature flag")]:
        def sites(text):
            return Counter(compact(line) for line in text.splitlines() if pattern.search(line))
        if sites(new) - sites(old) or len(pattern.findall(new)) > len(pattern.findall(old)):
            yield message
    if (NETWORK.match(name) or name == "am1-firmware.ino") and ALLOC.search(new):
        yield "RAM05 dynamic allocation in network/TLS/OTA code"
    if re.search(r"Firmware|OTA|Updater|DeviceTransport|^am1-firmware\.ino", name, re.I):
        for condition, body in Counter(loops(new)) - Counter(loops(old)):
            if not TIMED.search(condition):
                yield "OTA04 unbounded or unreviewed loop " + condition
        if path == "FirmwareHttp.h" and "if(now-progress>=15000||now-started>=120000)returnfinish(ExchangeResult::Interrupted," not in compact(new):
            yield "OTA04 HTTP deadlines lost"


def layout_change(path, patch, added):
    if path.startswith(("docs/", "tests/")) or path.endswith(".md") or path in ("tools/firmware_safety.py", "tools/check-cpp.sh"):
        return False
    if LAYOUT.search(path):
        return True
    # Initial CI mirrors the existing release settings, without changing them.
    if added and path in ("tools/build-safety.sh", ".github/workflows/firmware-safety.yml", "tools/check_safety.py"):
        return False
    if path == "tools/check_safety.py" and re.search(r"^[+-].*[0-9a-f]{64}", patch, re.M):
        return True
    return any(SETTING.search(line[1:]) for line in patch.splitlines() if line.startswith(("+", "-")))


def layout_errors(parent, revision):
    args = ["diff", "--no-renames", parent] + ([revision] if revision else [])
    files = git(*args, "--name-only").splitlines()
    additions = set(git(*args, "--diff-filter=A", "--name-only").splitlines())
    if not revision:
        additions.update(git("ls-files", "--others", "--exclude-standard").splitlines())
    changed = [p for p in set(files) | additions if layout_change(
        p, git(*args, "-U0", "--", p) if p in files else "+" + Path(p).read_text(errors="replace").replace("\n", "\n+"), p in additions)]
    if changed:
        note = git(*args, "-U0", "--", OVERRIDE)
        if not revision and OVERRIDE in additions:
            note = "+" + Path(OVERRIDE).read_text().replace("\n", "\n+")
        if not all(re.search(r"^\+" + key + r":\s*\S.{8,}", note, re.M)
                   for key in ("Reason", "Recovery", "Validation")):
            yield f"BRICK01 {revision or 'worktree'} {changed} require same-commit {OVERRIDE}"


def main(base, head):
    errors = []
    for commit in git("rev-list", base+".."+head).splitlines():
        errors.extend(layout_errors(commit+"^", commit))
    errors.extend(layout_errors("HEAD", ""))
    tracked = set(git("ls-tree", "-r", "--name-only", base).splitlines())
    files = set(git("ls-files", "--cached", "--others", "--exclude-standard").splitlines())
    for path in sorted(files | GUARDS.keys()):
        if path.startswith(("tests/", "tools/")) or Path(path).suffix not in (".ino",".cpp",".h",".hpp",".cc",".c",".inc"):
            continue
        old = git("show", base+":"+path) if path in tracked else ""
        new = Path(path).read_text() if Path(path).exists() else ""
        errors.extend(f"{path}: {reason}" for reason in violations(path, old, new))
    if errors:
        sys.exit("\n".join(errors))
    print("Firmware safety lint passed")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv)>1 else "HEAD", sys.argv[2] if len(sys.argv)>2 else "HEAD")
