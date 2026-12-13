"""Desktop shortcut creator for MTF ShadowRacket (Mario Tennis Fever PC recomp)."""

import os
import subprocess

def create_desktop_shortcut(game_dir: str, shortcut_name: str = "MTF ShadowRacket", target_exe: str = None) -> bool:
    """Creates a Windows desktop shortcut pointing to mtf.exe (or MTFLauncher.exe) in game_dir."""
    try:
        desktop_dir = os.path.join(os.environ.get("USERPROFILE", ""), "Desktop")
        if not os.path.exists(desktop_dir):
            desktop_dir = os.path.join(os.expanduser("~"), "Desktop")

        shortcut_path = os.path.join(desktop_dir, f"{shortcut_name}.lnk")

        if target_exe:
            chosen_exe = os.path.join(game_dir, target_exe)
        elif os.path.isfile(os.path.join(game_dir, "MTFLauncher.exe")):
            chosen_exe = os.path.join(game_dir, "MTFLauncher.exe")
        elif os.path.isfile(os.path.join(game_dir, "mtf.exe")):
            chosen_exe = os.path.join(game_dir, "mtf.exe")
        else:
            # Prefer the built tree's mtf.exe when the install root is the build folder's parent.
            for candidate in (
                os.path.join(game_dir, "build", "mtf111", "mtf.exe"),
                os.path.join(game_dir, "mtf.exe"),
            ):
                if os.path.isfile(candidate):
                    chosen_exe = candidate
                    break
            else:
                chosen_exe = os.path.join(game_dir, "mtf.exe")

        icon_path = os.path.join(game_dir, "mtf.ico")
        if not os.path.exists(icon_path):
            alt = os.path.join(os.path.dirname(__file__), "..", "runtime", "mtf.ico")
            if os.path.exists(alt):
                icon_path = os.path.abspath(alt)
            else:
                icon_path = chosen_exe

        ps_script = f"""
        $ws = New-Object -ComObject WScript.Shell
        $s = $ws.CreateShortcut('{shortcut_path}')
        $s.TargetPath = '{chosen_exe}'
        $s.WorkingDirectory = '{os.path.dirname(chosen_exe)}'
        $s.IconLocation = '{icon_path},0'
        $s.Description = 'MTF ShadowRacket — Mario Tennis Fever PC recomp'
        $s.Save()
        """

        res = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", ps_script],
                             capture_output=True, text=True, timeout=10)
        return res.returncode == 0 and os.path.exists(shortcut_path)
    except Exception as e:
        print(f"Error creating shortcut: {e}")
        return False
