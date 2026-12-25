#nullable enable
using Godot;
using System;

namespace AltoriaPlay;

/// <summary>
/// Capa CoreGUI inicial de AltoriaPlay para HUD y consola del Player.
/// Es una capa UI propia de Godot; no pretende ser una implementación compatible
/// con la API CoreGui de Roblox ni sustituye un sistema de replicación de juego.
/// </summary>
public partial class CoreGuiRuntime : CanvasLayer
{
    private Label? _statusLabel;
    private RichTextLabel? _log;
    private LineEdit? _command;
    private PanelContainer? _consolePanel;

    public event Action<string>? CommandSubmitted;

    public override void _Ready()
    {
        Layer = 20;
        var root = new Control();
        root.SetAnchorsPreset(Control.LayoutPreset.FullRect);
        AddChild(root);

        var hud = new PanelContainer
        {
            Position = new Vector2(16, 16),
            CustomMinimumSize = new Vector2(340, 92)
        };
        root.AddChild(hud);
        var hudBox = new VBoxContainer();
        hud.AddChild(hudBox);
        hudBox.AddChild(new Label { Text = "ALTORIAPLAY · PLAYER" });
        _statusLabel = new Label { Text = "Desconectado", AutowrapMode = TextServer.AutowrapMode.WordSmart };
        hudBox.AddChild(_statusLabel);

        var consoleToggle = new Button { Text = "Consola del jugador" };
        consoleToggle.Position = new Vector2(16, 118);
        consoleToggle.Pressed += () =>
        {
            if (_consolePanel != null) _consolePanel.Visible = !_consolePanel.Visible;
        };
        root.AddChild(consoleToggle);

        _consolePanel = new PanelContainer
        {
            Position = new Vector2(16, 156),
            CustomMinimumSize = new Vector2(430, 250),
            Visible = true
        };
        root.AddChild(_consolePanel);
        var consoleBox = new VBoxContainer();
        _consolePanel.AddChild(consoleBox);
        consoleBox.AddChild(new Label { Text = "CoreGUI · Consola" });
        _log = new RichTextLabel
        {
            CustomMinimumSize = new Vector2(400, 170),
            FitContent = false,
            ScrollFollowing = true
        };
        consoleBox.AddChild(_log);
        _command = new LineEdit { PlaceholderText = "Comando local (p. ej. help)" };
        _command.TextSubmitted += text =>
        {
            if (string.IsNullOrWhiteSpace(text)) return;
            CommandSubmitted?.Invoke(text);
            _command.Text = "";
        };
        consoleBox.AddChild(_command);
    }

    public void SetStatus(string status)
    {
        if (_statusLabel != null) _statusLabel.Text = status;
    }

    public void WriteLine(string message)
    {
        if (_log == null) return;
        _log.AppendText(message.Replace("[", "\\[").Replace("]", "\\]") + "\n");
    }

    public void ClearLog()
    {
        _log?.Clear();
    }

    public void SetConsoleVisible(bool visible)
    {
        if (_consolePanel != null) _consolePanel.Visible = visible;
    }
}
