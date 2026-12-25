#nullable enable
using System;
using System.IO;
using Godot;
using Godot.Collections;

namespace AltoriaPlay.Formats;

/// <summary>GLB/glTF 2.0 loader backed by Godot's official glTF importer.</summary>
public static class AltoriaGLBImporter
{
    public static Node3D ImportFile(string path)
    {
        if (!System.IO.File.Exists(path)) throw new FileNotFoundException("glTF/GLB file was not found.", path);
        var extension = Path.GetExtension(path).ToLowerInvariant();
        if (extension is not ".glb" and not ".gltf") throw new InvalidDataException("Expected a .glb or .gltf file.");
        var info = new FileInfo(path);
        if (info.Length <= 0 || info.Length > AltoriaFormatDecoder.MaxModelBytes)
            throw new InvalidDataException("glTF/GLB file is empty or exceeds 50 MiB.");

        var document = new GltfDocument();
        var state = new GltfState();
        var error = document.AppendFromFile(path, state);
        if (error != Error.Ok) throw new InvalidDataException($"Godot glTF importer failed ({error}).");
        var imported = document.GenerateScene(state);
        if (imported == null) throw new InvalidDataException("Godot glTF importer produced an empty scene.");
        if (imported is Node3D node3D) return node3D;
        var wrapper = new Node3D { Name = Path.GetFileNameWithoutExtension(path) };
        wrapper.AddChild(imported);
        return wrapper;
    }

    public static Node3D ImportBytes(byte[] bytes, string fileName = "model.glb", AltoriaAssetResolver? resolver = null)
    {
        if (bytes == null || bytes.Length == 0 || bytes.Length > AltoriaFormatDecoder.MaxModelBytes)
            throw new InvalidDataException("glTF/GLB payload is empty or exceeds 50 MiB.");
        var extension = Path.GetExtension(fileName).ToLowerInvariant();
        var hasGlbHeader = bytes.Length >= 4 && System.Text.Encoding.ASCII.GetString(bytes, 0, 4) == "glTF";
        if (hasGlbHeader) extension = ".glb";
        else if (extension is not ".glb" and not ".gltf") extension = ".gltf";
        // GLB is self-contained. A .gltf JSON document can also be loaded from bytes
        // when all buffers and images are embedded as data URIs. Relative external
        // dependencies cannot be reconstructed without the source directory; those
        // files must be opened through ImportFile(path) or packaged as GLB.
        resolver ??= new AltoriaAssetResolver();
        var cachedPath = resolver.CreateCachePath("model" + extension);
        try
        {
            System.IO.File.WriteAllBytes(cachedPath, bytes);
            try
            {
                return ImportFile(cachedPath);
            }
            catch (Exception ex) when (extension == ".gltf")
            {
                throw new InvalidDataException(
                    "Could not import the .gltf payload. If it references external .bin or image files, import the original .gltf from its folder or package it as .glb. Embedded data-URI resources are supported.", ex);
            }
        }
        finally
        {
            try { System.IO.File.Delete(cachedPath); } catch { }
        }
    }

    public static void ExportFile(Node sceneRoot, string path)
    {
        if (sceneRoot == null) throw new ArgumentNullException(nameof(sceneRoot));
        if (string.IsNullOrWhiteSpace(path)) throw new ArgumentException("Output path is required.", nameof(path));
        var extension = Path.GetExtension(path).ToLowerInvariant();
        if (extension is not ".glb" and not ".gltf") throw new InvalidDataException("glTF export path must end in .glb or .gltf.");
        var document = new GltfDocument();
        var state = new GltfState();
        var appendError = document.AppendFromScene(sceneRoot, state);
        if (appendError != Error.Ok) throw new InvalidDataException($"Godot glTF scene conversion failed ({appendError}).");
        var error = document.WriteToFilesystem(state, path);
        if (error != Error.Ok) throw new IOException($"Godot glTF exporter failed ({error}).");
    }
}
