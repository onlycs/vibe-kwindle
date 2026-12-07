# KWin's plugin ABI is private and changes between releases, so this must be
# built against the exact kwin that runs: always callPackage it with the
# system's own pkgs (the NixOS module and overlay do that).
{
  lib,
  stdenv,
  cmake,
  kdePackages,
}:
stdenv.mkDerivation {
  pname = "vibe-kwindle";
  version = "0.1.0-kwin${kdePackages.kwin.version}";

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./CMakeLists.txt
      ./src
    ];
  };

  nativeBuildInputs = [
    cmake
    kdePackages.extra-cmake-modules
  ];

  buildInputs = [
    kdePackages.kwin
    kdePackages.kconfig
    kdePackages.kcoreaddons
    kdePackages.kglobalaccel
    kdePackages.qtbase
    kdePackages.wayland
  ];

  dontWrapQtApps = true;

  meta = {
    description = "Hyprland-style dwindle tiling and animations for KWin, as native C++ plugins";
    homepage = "https://github.com/onlycs/vibe-kwindle";
    license = with lib.licenses; [
      mpl20
      bsd3
    ];
    platforms = lib.platforms.linux;
  };
}
