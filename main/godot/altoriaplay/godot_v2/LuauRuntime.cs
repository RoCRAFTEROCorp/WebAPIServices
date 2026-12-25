#nullable enable
using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace AltoriaPlay;

/// <summary>
/// Adaptador opcional al ejecutable oficial/externo `luau`.
/// El ZIP no incluye un binario de Luau ni un enlace nativo; esta clase no finge
/// embeber el runtime. Ejecuta scripts locales confiables en un proceso separado.
/// </summary>
public static class LuauRuntime
{
    public static string? ResolveExecutable()
    {
        var configured = Environment.GetEnvironmentVariable("ALTORIAPLAY_LUAU_EXECUTABLE");
        if (!string.IsNullOrWhiteSpace(configured) && File.Exists(configured)) return configured;

        var executableName = OperatingSystem.IsWindows() ? "luau.exe" : "luau";
        var path = Environment.GetEnvironmentVariable("PATH") ?? "";
        foreach (var directory in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            var candidate = Path.Combine(directory.Trim('"'), executableName);
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    public static async Task<(bool Ok, string Output)> RunAsync(string source, CancellationToken cancellationToken = default)
    {
        var executable = ResolveExecutable();
        if (executable == null)
            return (false, "No se encontró el ejecutable `luau`. Instálalo y establece ALTORIAPLAY_LUAU_EXECUTABLE o añádelo a PATH.");

        var workDir = Path.Combine(Path.GetTempPath(), "AltoriaPlayLuau");
        Directory.CreateDirectory(workDir);
        var scriptPath = Path.Combine(workDir, $"script_{Guid.NewGuid():N}.luau");
        await File.WriteAllTextAsync(scriptPath, source, new UTF8Encoding(false), cancellationToken);

        try
        {
            using var process = new Process
            {
                StartInfo = new ProcessStartInfo
                {
                    FileName = executable,
                    WorkingDirectory = workDir,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                }
            };
            process.StartInfo.ArgumentList.Add(scriptPath);
            if (!process.Start()) return (false, "No se pudo iniciar Luau.");

            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(15));
            var stdoutTask = process.StandardOutput.ReadToEndAsync(timeout.Token);
            var stderrTask = process.StandardError.ReadToEndAsync(timeout.Token);
            try
            {
                await process.WaitForExitAsync(timeout.Token);
            }
            catch (OperationCanceledException)
            {
                try { process.Kill(entireProcessTree: true); } catch { }
                return (false, "La ejecución de Luau superó el límite de 15 segundos o fue cancelada.");
            }

            var output = (await stdoutTask) + (await stderrTask);
            if (output.Length > 256_000) output = output[..256_000] + "\n[Salida truncada]";
            return (process.ExitCode == 0, output.Trim());
        }
        catch (Exception ex)
        {
            return (false, "Error ejecutando Luau: " + ex.Message);
        }
        finally
        {
            try { File.Delete(scriptPath); } catch { }
        }
    }
}
