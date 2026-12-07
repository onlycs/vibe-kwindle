{
  config,
  lib,
  pkgs,
  ...
}:

let
  cfg = config.programs.vibe-kwindle;
in
{
  options.programs.vibe-kwindle = {
    enable = lib.mkEnableOption "Hyprland-style dwindle tiling for KWin";

    package = lib.mkOption {
      type = lib.types.package;
      # Built from the system's pkgs so it matches the running kwin exactly.
      default = pkgs.callPackage ./package.nix { };
      defaultText = lib.literalExpression "pkgs.callPackage ./package.nix { }";
      description = "The plugin package. Must be built against the same kwin as services.desktopManager.plasma6.";
    };
  };

  config = lib.mkIf cfg.enable {
    # Installed system-wide so kwin_wayland finds it on QT_PLUGIN_PATH.
    # Enable it per user in kwinrc:
    #   [Plugins] dwindleEnabled=true, dwindleanimEnabled=true
    environment.systemPackages = [ cfg.package ];
  };
}
