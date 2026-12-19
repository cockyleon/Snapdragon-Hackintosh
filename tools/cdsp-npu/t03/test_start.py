# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the T03 wrapper with fake macOS services and no hardware access."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest

WRAPPER = Path(__file__).with_name("start.sh")
STUBS = {
    '$EUID': '0',
    'cd "$(dirname "$0")"': 'cd "$PWD"',
    '/bin/sh ./x1e-cdsp-npu-boot.sh': 'bringup',
    'exec /usr/local/bin/x1e-npud': 'echo npud-start',
    './module-check 2>&1': 'test_module 2>&1',
    'mktemp /private/tmp/x1e-module.XXXXXXXX': 'mktemp ./test.XXXXXXXX',
    '/Library/LaunchDaemons/com.x1e.aned.plist': './no-launch-job',
}

MOCKS = r'''
uname(){ if [[ $1 == -s ]];then echo Darwin;else echo 27.3.0;fi; }
sw_vers(){ echo 26C60; }
shasum(){ [[ $failcase != hash ]]; }
codesign(){ [[ $failcase != signature ]]; }
cmp(){ [[ $failcase != mismatch ]]; }
pgrep(){ [[ $failcase == running ]]; }
sleep(){ :; }
sysctl(){
 if [[ "$2" == debug.x1e_cdsp_pas ]];then
  if [[ $failcase == pas ]]; then echo 11;else echo 0;fi
 elif [[ $failcase == busy || ($failcase == latebusy && $booted == 1) ]];then echo activeNpu=1
 elif [[ $failcase == leak && -e "$PWD/marker" ]];then echo activeNpu=0 cbMask=0x3
 else echo 'stage=11 glinkUp=1 rootPdStage=5 activeNpu=0 cbMask=0x1 invErr=0 invTo=0 coherent=1 irqEn=1';fi
}
booted=0
bringup(){ echo boot; booted=1; [[ $failcase != boot ]]; }
test_module(){
 touch marker
 [[ $failcase == module ]] && return 2
 [[ $failcase == noopen ]] || echo 'h=0 m=0 sc=0xff rc=0x0 path=apps_mem'
 [[ $failcase == nomap ]] || echo '[x1e-npu-lst] apps_mem_map heap=25 -> kr=0x0 dsp=0x0'
 [[ $failcase == nounmap ]] || echo '[x1e-npu-lst] apps_mem_unmap vadsp=0x111 -> kr=0x0 dsp=0x0'
 [[ $failcase != badmap ]] || echo '[x1e-npu-lst] apps_mem_map heap=25 -> kr=0x1 dsp=0x0'
 return 0
}
'''


class StartupTest(unittest.TestCase):
    def test_guards(self):
        script = WRAPPER.read_text()
        for original, stub in STUBS.items():
            self.assertEqual(script.count(original), 1, original)
            script = script.replace(original, stub)
        early = "hash signature mismatch running pas busy".split()
        later = "latebusy boot module leak noopen nomap nounmap badmap ok".split()
        for case in early + later:
            with self.subTest(case=case), TemporaryDirectory() as temp:
                result = subprocess.run(
                    ["bash", "-c", MOCKS + script], cwd=temp, timeout=5,
                    env=dict(os.environ, failcase=case), text=True, capture_output=True,
                )
                self.assertEqual(result.stdout.splitlines().count("boot"), int(case in later))
                self.assertEqual((Path(temp) / "marker").exists(), case in later[2:])
                self.assertEqual(result.returncode == 0, case == "ok", result.stderr)
                self.assertEqual("npud-start" in result.stdout, case == "ok")


if __name__ == "__main__":
    unittest.main()
