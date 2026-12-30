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
          # The linters of each language's guide (docs/standards/style.md; task lint)
          cpplint
          python3Packages.pylint
          shellcheck
          eslint
          nodejs-slim.out # offline Frida helper tests
          prettier # formats tools/frida (nix fmt)
          markdownlint-cli2 # checks the Markdown (task lint-markdown)
          gcovr # the unit tests' coverage (task coverage)
          dotnet-sdk_10 # the census extractor (tools/census, task census-build) and its formatter
        ];
        # read by cmake/clang-cl-cross.cmake
        WINSDK_DIR = pkgs.windows.sdk;
        # The .NET CLI reports usage to Microsoft unless told not to.
        DOTNET_CLI_TELEMETRY_OPTOUT = "1";
        DOTNET_NOLOGO = "1";
      };
    });

    # `nix fmt`: clang-format (the dev shell's, so versions match) for C/C++, gersemi for CMake,
    # alejandra for Nix, ruff for Python (and its imports), prettier for JavaScript, dotnet format
    # for C# (tools/census, from .editorconfig). Markdown is only checked (task lint-markdown):
    # markdownlint's fixes rewrote `__init__` outside code as bold. `nix fmt -- --check` changes
    # nothing and fails if a file isn't formatted (task fmt-check).
    formatter = forAll (pkgs:
      pkgs.writeShellApplication {
        name = "fmt";
        runtimeInputs = with pkgs; [
          llvmPackages.clang-unwrapped
          gersemi
          alejandra
          ruff
          prettier
          dotnet-sdk_10
        ];
        text = ''
          export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
          cd "$(git rev-parse --show-toplevel)"
          files() { git ls-files -z --cached --others --exclude-standard -- "$@"; }
          if [ "''${1:-}" = --check ]; then
            status=0
            files '*.c' '*.cc' '*.h' | xargs -0 -r clang-format --dry-run -Werror || status=1
            files 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake' | xargs -0 -r gersemi --check -q || status=1
            files '*.nix' | xargs -0 -r alejandra -q --check || status=1
            files '*.py' | xargs -0 -r ruff format -q --check || status=1
            files '*.py' | xargs -0 -r ruff check -q || status=1
            files '*.js' '*.cjs' | xargs -0 -r prettier --check --log-level warn || status=1
            dotnet format whitespace --folder tools/census --verify-no-changes || status=1
            [ "$status" = 0 ] || echo "Not formatted: run task fmt" >&2
            exit "$status"
          fi
          files '*.c' '*.cc' '*.h' | xargs -0 -r clang-format -i
          files 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake' | xargs -0 -r gersemi -i -q
          files '*.nix' | xargs -0 -r alejandra -q
          files '*.py' | xargs -0 -r ruff check -q --fix
          files '*.py' | xargs -0 -r ruff format -q
          files '*.js' '*.cjs' | xargs -0 -r prettier --write --log-level warn
          dotnet format whitespace --folder tools/census
        '';
      });
  };
}
