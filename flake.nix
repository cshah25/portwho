{
  description = "portwho - live sockets, connections and per-connection throughput (ncurses TUI)";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      # portwho talks to the kernel via sock_diag netlink, so Linux only.
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forAllSystems (pkgs: {
        portwho = pkgs.stdenv.mkDerivation {
          pname = "portwho";
          version = "1.0.0-unstable-${self.shortRev or self.dirtyShortRev or "dirty"}";

          src = self;

          nativeBuildInputs = [ pkgs.pkg-config ];
          buildInputs = [ pkgs.ncurses ];

          makeFlags = [
            "CC=${pkgs.stdenv.cc.targetPrefix}cc"
            "PREFIX=${placeholder "out"}"
          ];

          doCheck = true;
          checkTarget = "test";

          meta = {
            description = "Live sockets, connections and per-connection throughput";
            homepage = "https://github.com/cshah25/portwho";
            license = pkgs.lib.licenses.mit;
            platforms = pkgs.lib.platforms.linux;
            mainProgram = "portwho";
          };
        };
        default = self.packages.${pkgs.stdenv.hostPlatform.system}.portwho;
      });

      overlays.default = final: _prev: {
        portwho = self.packages.${final.stdenv.hostPlatform.system}.portwho;
      };

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.portwho ];
        };
      });

      formatter = forAllSystems (pkgs: pkgs.nixfmt);
    };
}
