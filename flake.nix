{
  description = "code-vein-ap: Archipelago randomizer mod for Code Vein";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = {nixpkgs, ...}: let
    systems = ["x86_64-linux" "aarch64-linux" "x86_64-darwin" "aarch64-darwin"];
    forAll = f:
      nixpkgs.lib.genAttrs systems (system:
        f (import nixpkgs {
          inherit system;
          # The dev shell cross-compiles for Windows against Microsoft's CRT and Windows SDK, which
          # nixpkgs downloads only once you accept the Microsoft Visual Studio license
          # (https://visualstudio.microsoft.com/license-terms/mt644918/). Using this shell means you do.
          config.microsoftVisualStudioLicenseAccepted = true;
          config.allowUnfreePredicate = pkg: builtins.elem (nixpkgs.lib.getName pkg) ["win-sdk" "xwin-fetch-msvc"];
        }));
  in {
    devShells = forAll (pkgs: {
      # mkShell: stdenv's compiler builds the layers' portable parts natively (the native preset)
      default = pkgs.mkShell {
        packages = with pkgs; [
          llvmPackages.clang-unwrapped # clang-cl
          llvmPackages.bintools-unwrapped # lld-link, llvm-rc, llvm-mt
          cmake
          ninja
          go-task # task: the commands in Taskfile.yaml
          python3 # tools/
          ruff # formats tools/ (nix fmt)
          gersemi # formats CMake files (nix fmt)
          gcovr # the unit tests' coverage (task coverage)
        ];
        # read by cmake/clang-cl-cross.cmake
        WINSDK_DIR = pkgs.windows.sdk;
      };
    });

    # `nix fmt`: clang-format (the dev shell's, so versions match) for C/C++, gersemi for CMake,
    # alejandra for Nix, ruff for Python. `nix fmt -- --check` changes nothing and fails if a file
    # isn't formatted (task fmt-check).
    formatter = forAll (pkgs:
      pkgs.writeShellApplication {
        name = "fmt";
        runtimeInputs = [pkgs.llvmPackages.clang-unwrapped pkgs.gersemi pkgs.alejandra pkgs.ruff];
        text = ''
          cd "$(git rev-parse --show-toplevel)"
          files() { git ls-files -z --cached --others --exclude-standard -- "$@"; }
          if [ "''${1:-}" = --check ]; then
            status=0
            files '*.c' '*.h' '*.cpp' '*.hpp' | xargs -0 -r clang-format --dry-run -Werror || status=1
            files 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake' | xargs -0 -r gersemi --check -q || status=1
            files '*.nix' | xargs -0 -r alejandra -q --check || status=1
            files '*.py' | xargs -0 -r ruff format -q --check || status=1
            [ "$status" = 0 ] || echo "Not formatted: run task fmt" >&2
            exit "$status"
          fi
          files '*.c' '*.h' '*.cpp' '*.hpp' | xargs -0 -r clang-format -i
          files 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake' | xargs -0 -r gersemi -i -q
          files '*.nix' | xargs -0 -r alejandra -q
          files '*.py' | xargs -0 -r ruff format -q
        '';
      });
  };
}
