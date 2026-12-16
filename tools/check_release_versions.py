"""Check the version defaults used for both packages before shipping."""
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
ios = (root / "ios/project.yml").read_text(encoding="utf-8")
android = (root / "tools/build_launcher_apk.sh").read_text(encoding="utf-8")
version = re.search(r'MARKETING_VERSION: "([0-9.]+)"', ios)[1]
build = int(re.search(r'CURRENT_PROJECT_VERSION: "(\d+)"', ios)[1])
assert version == "0.1.3" and build > 643, (version, build)
assert 'DEFAULT_VERSION="' + version + '"' in android
assert "0.1.$VERSION_CODE" not in android
assert "VERSION_CODE=" + str(build) in android
print("Android and iOS", version, build)
