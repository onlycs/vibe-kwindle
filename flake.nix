{
  description = "Hyprland-style dwindle tiling and animations for KWin";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = fn: nixpkgs.lib.genAttrs systems (system: fn nixpkgs.legacyPackages.${system});
    in
    {
      overlays.default = final: prev: {
        vibe-kwindle = final.callPackage ./package.nix { };
      };

      packages = forAllSystems (pkgs: rec {
        vibe-kwindle = pkgs.callPackage ./package.nix { };
        default = vibe-kwindle;
      });

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ];
          packages = with pkgs; [
            clang-tools
            gdb
          ];
        };
      });

      nixosModules.default = import ./nixos-module.nix;
    };
}
