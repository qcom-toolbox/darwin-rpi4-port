#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Make a local administrator account for a XNU root that is still a folder (as Setup Assistant would).

  mac_user.py DATA_TEMPLATE LOGIN_FILE OUT [PICTURE.jpg]
DATA_TEMPLATE: System/Library/Templates/Data of the owner's own XNU; LOGIN_FILE: one line "name:password",
written with a random password if it is not there; OUT: folder that is then copied over the root; PICTURE: for the desktop.
The home folder has a file .new-home ("uid:gid"); /etc/rc.server gives the folder to its user at the first boot.
"""
import datetime, hashlib, os, plistlib, secrets, shutil, sys, uuid

template, login, out = sys.argv[1:4]
picture = sys.argv[4] if len(sys.argv) > 4 else ""
system_version = template + "/../../CoreServices/SystemVersion.plist"
if not os.path.exists(login):
    with open(login, "w", newline="\n") as f:
        f.write("pi:" + "".join(secrets.choice("abcdefghijkmnpqrstuvwxyz") for _ in range(8)) + "\n")
name, password = open(login).read().strip().split(":", 1)
uid, gid, home = 501, 20, "/Users/" + name
guid = str(uuid.uuid5(uuid.NAMESPACE_DNS, name + ".darwin-rpi4.invalid")).upper()

salt, rounds = secrets.token_bytes(32), 20000
key = hashlib.pbkdf2_hmac("sha512", password.encode(), salt, rounds, 128)
shadow = plistlib.dumps({"SALTED-SHA512-PBKDF2": {"entropy": key, "salt": salt, "iterations": rounds}}, fmt=plistlib.FMT_BINARY)
user = {"name": [name], "realname": [name.capitalize()], "uid": [str(uid)], "gid": [str(gid)], "home": [home], "shell": ["/bin/zsh"],
        "generateduid": [guid], "passwd": ["********"], "ShadowHashData": [shadow],
        # the second one keeps XNU from giving this user a SecureToken, which needs APFS and a Secure Enclave
        "authentication_authority": [";ShadowHash;HASHLIST:<SALTED-SHA512-PBKDF2>", ";DisabledTags;SecureToken"]}
node = "/private/var/db/dslocal/nodes/Default/"


def save(path, value):
    os.makedirs(os.path.dirname(out + path), exist_ok=True)
    with open(out + path, "wb") as f:
        plistlib.dump(value, f, fmt=plistlib.FMT_BINARY)
    os.chmod(out + path, 0o600)


save(node + "users/" + name + ".plist", user)
with open(template + node + "groups/admin.plist", "rb") as f:
    admin = plistlib.load(f)
admin.setdefault("users", []).append(name)
admin.setdefault("groupmembers", []).append(guid)
save(node + "groups/admin.plist", admin)

for part in ("Non_localized", "English.lproj"):
    shutil.copytree(template + "/Library/User Template/" + part, out + home, symlinks=True, dirs_exist_ok=True)
# Setup Assistant would run before the first desktop: iCloud, Siri, Touch ID ... All of it counts as seen.
seen = ("Accessibility ActivationLock AppStore AppearanceSetup ApplePaySetup CloudSetup LockdownMode Privacy ScreenTime SiriSetup "
        "SyncSetup SyncSetup2 TermsOfAddress TouchIDSetup iCloudLoginForStorageServices").split()
versions = "Cloud Diagnostics Intelligence Siri Sync iCloudStorageServices AgeRangeSelection".split()
with open(system_version, "rb") as f:
    v = plistlib.load(f)
save(home + "/Library/Preferences/com.apple.SetupAssistant.plist",
     {**{"DidSee" + k: True for k in seen}, **{f"LastSeen{k}ProductVersion": v["ProductVersion"] for k in versions},
      "DidSeeNewFeaturesProductVersion": v["ProductVersion"], "LastSeenBuddyBuildVersion": v["ProductBuildVersion"],
      "PreviousSystemVersion": v["ProductVersion"], "PreviousBuildVersion": v["ProductBuildVersion"]})
open(out + home + "/.skipbuddy", "w").close()
# Unless GPU=1, all drawing is done by the processor
if not os.environ.get("GPU"):
    save(home + "/Library/Preferences/com.apple.universalaccess.plist", {"reduceTransparency": True, "reduceMotion": True})
if picture:     # the choice that System Settings stores for "one picture on every screen and every space"
    shown = "/Users/Shared/Wallpaper/desktop.jpg"
    os.makedirs(os.path.dirname(out + shown), exist_ok=True)
    shutil.copyfile(picture, out + shown)
    choice = plistlib.dumps({"type": "imageFile", "url": {"relative": "file://" + shown}}, fmt=plistlib.FMT_BINARY)
    now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None, microsecond=0)
    linked = {"Type": "linked", "Linked": {"LastSet": now, "LastUse": now, "Content": {
        "Choices": [{"Provider": "com.apple.wallpaper.choice.image", "Configuration": choice, "Files": []}],
        "EncodedOptionValues": "$null", "Shuffle": "$null"}}}
    save(home + "/Library/Application Support/com.apple.wallpaper/Store/Index.plist",
         {"AllSpacesAndDisplays": linked, "SystemDefault": linked, "Displays": {}, "Spaces": {}})
for path, dirs, files in os.walk(out + home):
    os.chmod(path, 0o755 if path in (out + home, out + home + "/Public") else 0o700)
with open(out + home + "/.new-home", "w") as f:
    f.write(f"{uid}:{gid}\n")
print(f"{name}: uid {uid}, home {home}")
