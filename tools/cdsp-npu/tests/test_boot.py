# SPDX-License-Identifier: MIT
"""Run the real launch wrappers with shell functions replacing all hardware I/O."""
from pathlib import Path
import subprocess
import unittest

BOOT = 'x1e-cdsp-npu-boot.sh'
NPUD = 'x1e-npud-launch.sh'
SCRIPT = (Path(__file__).resolve().parents[1] / 'boot.sh').read_text()
MOCK = r'''
clock=0
sleep() { clock=$((clock + $1)); }
pgrep() {
    case "$1 $2" in
        '-x WindowServer') [ "$clock" -ge 2 ] ;;
        '-x Dock') [ "$clock" -ge "$login" ] && [ "$clock" -lt "$logout" ] ;;
        *) return 1 ;;
    esac
}
stat() {
    if [ "$clock" -ge "$login" ] && [ "$clock" -lt "$logout" ]; then
        echo "$console_user"
    else
        echo "root"
    fi
}
sysctl() {
    case "$1 $2" in
        '-w '*)
            echo "write $2 at $clock" >&2
            [ "$2" != "$reject" ] || return 1
            case $2 in
                debug.x1e_cdsp_irq=1) irq=1 ;;
                debug.x1e_cdsp_coherent=1) coherent=1 ;;
            esac ;;
        '-n debug.x1e_vpu_status')
            [ "$clock" -ge "$ready" ] && [ "$clock" -lt "$stop" ] || return 1
            st="${vpu_st:-20}"
            if [ -n "${vpu_mid_st:-}" ] && [ "$clock" -ge "${vpu_mid_from:-9999}" ] && [ "$clock" -lt "${vpu_mid_until:-0}" ]; then
                st="$vpu_mid_st"
            elif [ -n "${vpu_final_st:-}" ] && [ "$clock" -ge "${vpu_mid_until:-9999}" ]; then
                st="$vpu_final_st"
            fi
            if [ "$clock" -lt "$busy_until" ]; then
                enc=$clock
            else
                enc=$busy_until
            fi
            echo "st=$st err=${vpu_err:-0} cb=72 sysErr=$err rst=0 enc=$enc dec=0 ${vpu_tail:-[READY]}" ;;
        '-n debug.x1e_cdsp_fw') echo 1 ;;
        '-n debug.x1e_cdsp_pas')
            if [ "$clock" -ge "$change" ]; then echo 7; else echo "$pas"; fi ;;
        '-n debug.x1e_cdsp_stats')
            echo "stage=11 glinkUp=$link poller=1 rootPdStage=$root calls=0" ;;
        '-n debug.x1e_cdsp_irq') echo "$irq" ;;
        '-n debug.x1e_cdsp_coherent') echo "$coherent" ;;
        *) return 1 ;;
    esac
}
'''


class BootTest(unittest.TestCase):
    def invoke(self, job=BOOT, success=False, **kwargs):
        env = dict(login=2, logout=1200, console_user='music', ready=4,
                   busy_until=0, stop=1200, change=1200, err=0, pas=0,
                   link=1, root=5, irq=0, coherent=0, reject='')
        env.update(kwargs)
        program = SCRIPT.replace('exec /usr/local/bin/x1e-npud', 'echo launched; exit 0')
        result = subprocess.run(['/bin/sh', '-c', MOCK + program, job],
                                env={k: str(v) for k, v in env.items()},
                                capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode == 0, success, result.stderr)
        self.assertEqual('launched' in result.stdout, success and job == NPUD)
        return [line for line in result.stderr.splitlines() if line.startswith('write ')]

    def test_cold_boot(self):
        self.assertEqual(self.invoke(success=True), [
            'write debug.x1e_cdsp_fw=1 at 57', 'write debug.x1e_cdsp_pas=2 at 57',
            'write debug.x1e_cdsp_irq=1 at 57', 'write debug.x1e_cdsp_coherent=1 at 57'])
        self.assertEqual(self.invoke(ready=77, success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 87')
        self.assertEqual(self.invoke(ready=185, success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 195')

    def test_delayed_login_and_vpu_busy(self):
        # Delayed unlock at t=55 must settle 45s after login + 10s quiet VPU
        self.assertEqual(self.invoke(login=55, busy_until=70, success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 110')
        # Active VPU sessions ticking past t=100 delay PAS until 10s after busy ends
        self.assertEqual(self.invoke(login=55, busy_until=105, success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 115')
        # Never boot if user never logs in or console stays at loginwindow
        self.assertFalse(self.invoke(login=601))
        self.assertFalse(self.invoke(console_user='loginwindow'))
        self.assertFalse(self.invoke(console_user='root'))
        # Never boot if user logs out right as VPU becomes quiet
        self.assertFalse(self.invoke(logout=57))

    def test_no_pas_replay(self):
        for pas in ('', 1, 7, 10, -1):
            self.assertFalse(self.invoke(pas=pas))
        self.assertFalse(self.invoke(change=56))
        self.assertFalse(self.invoke(success=True, pas=11, irq=1, coherent=1))
        self.assertEqual(len(self.invoke(reject='debug.x1e_cdsp_pas=2')), 2)

    def test_video_timeout_or_loss(self):
        self.assertFalse(self.invoke(ready=350))
        self.assertFalse(self.invoke(busy_until=400))
        self.assertFalse(self.invoke(err=1))
        self.assertFalse(self.invoke(vpu_err=-5))
        self.assertFalse(self.invoke(vpu_st=9))
        self.assertFalse(self.invoke(vpu_st=-5))
        self.assertFalse(self.invoke(stop=56))

    def test_vpu_never_started_or_idle_off(self):
        # Dynamic wallpaper bypassed -> VPU stays cleanly idle at st=0 err=0 sysErr=0
        self.assertEqual(self.invoke(vpu_st=0, vpu_tail='[idle]', success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 57')
        # VPU idle auto power-off (st=20 ... [IDLE_OFF ...]) is also quiet and allowed
        self.assertEqual(self.invoke(vpu_st=20, vpu_tail='idleOff=1 [IDLE_OFF (MVS0/MVS0C collapsed, n=1)]',
                                     success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 57')
        # If VPU wakes mid-quiet window (st=0 -> st=9 -> st=20), stability counter resets until st=20 is quiet 10s
        self.assertEqual(self.invoke(vpu_st=0, vpu_mid_st=9, vpu_mid_from=52, vpu_mid_until=60,
                                     vpu_final_st=20, success=True)[1],
                         'write debug.x1e_cdsp_pas=2 at 70')

    def test_transport_and_npud(self):
        for key in ('root', 'link'):
            self.assertFalse(self.invoke(pas=11, **{key: 0}))
        for key in ('root', 'link', 'irq', 'coherent'):
            inputs = dict(irq=1, coherent=1)
            inputs[key] = 0
            self.assertFalse(self.invoke(NPUD, **inputs))
        self.assertFalse(self.invoke(NPUD, success=True, irq=1, coherent=1))


if __name__ == '__main__':
    unittest.main()
