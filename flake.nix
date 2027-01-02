{
  description = "celg C11 core and C++20 example development environment";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";

  # Nixpkgs 26.11 dropped Intel macOS support.
  inputs.intelDarwin.url = "github:NixOS/nixpkgs/nixpkgs-26.05-darwin";

  outputs = { nixpkgs, intelDarwin, ... }: {
    devShells = nixpkgs.lib.genAttrs [
      "aarch64-darwin"
      "x86_64-darwin"
      "aarch64-linux"
      "x86_64-linux"
    ] (system:
      let
        source = if system == "x86_64-darwin" then intelDarwin else nixpkgs;
        pkgs = source.legacyPackages.${system};
      in {
        default = pkgs.mkShell {
          # Avoid Nix's _FORTIFY_SOURCE conflicting with Debug (-O0) and ASan/UBSan.
          hardeningDisable = [ "fortify" ];
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config ];
          buildInputs = with pkgs; [
            sdl3 sdl3-ttf dejavu_fonts
            # Private dependencies queried by pkg-config for SDL3_ttf.
            harfbuzz freetype glib libsysprof-capture pcre2 plutosvg plutovg
          ];
          CELG_DEFAULT_FONT = "${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSansMono.ttf";
        };
        web = pkgs.mkShell {
          nativeBuildInputs = with pkgs; [ emscripten cmake ninja python3 ];
          buildInputs = with pkgs; [ dejavu_fonts ];
          CELG_WEB_MONO_FONT = "${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSansMono.ttf";
          CELG_WEB_PROP_FONT = "${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSans.ttf";
        };
      });
  };
}
