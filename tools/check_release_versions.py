"""Check the version defaults used for both packages before shipping."""
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
ios = (root / "ios/project.yml").read_text(encoding="utf-8")
android = (root / "tools/build_launcher_apk.sh").read_text(encoding="utf-8")
ios_version = re.search(r'MARKETING_VERSION: "([0-9.]+)"', ios)[1]
ios_build = int(re.search(r'CURRENT_PROJECT_VERSION: "(\d+)"', ios)[1])
version = re.search(r'DEFAULT_VERSION="([0-9.]+)"', android)[1]
build = int(re.search(r'^VERSION_CODE=(\d+)', android, re.M)[1])
# The two platforms release separately. Each build number must move past the one already published.
assert ios_version == "0.1.3" and ios_build > 643, (ios_version, ios_build)
assert version == "0.1.4" and build > 644, (version, build)
assert "0.1.$VERSION_CODE" not in android
print("Android", version, build, "iOS", ios_version, ios_build)
