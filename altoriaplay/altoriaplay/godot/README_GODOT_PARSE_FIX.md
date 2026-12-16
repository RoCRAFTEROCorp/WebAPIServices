# Verifying the Godot 4.8 GDScript parse fix

Run these from the `altoriaplay/godot` directory in PowerShell, using the Godot 4.8 executable path installed on your PC.

```powershell
& "C:\Godot\Godot_v4.8-stable_win64.exe" --headless --path . --editor --quit
```

Then run the format smoke test:

```powershell
& "C:\Godot\Godot_v4.8-stable_win64.exe" --headless --path . --script res://tests/format_codec_smoke.gd
```

The original parse failure came from using `:=` in function parameter defaults. GDScript parameter defaults use `=`. The invalid declarations in the platform, ENet, and format-codec scripts have been corrected. The HTTP JSON request helper was also corrected to pass a String to `HTTPRequest.request()`; binary upload helpers continue to use `request_raw()`.
