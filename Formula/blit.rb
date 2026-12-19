# blit from its sources, with Homebrew: this repository is its own tap.
#   brew tap ESiegman/blit https://github.com/ESiegman/blit
#   brew install ESiegman/blit/blit          (the latest release)
#   brew install --HEAD ESiegman/blit/blit   (main)
# The release workflow moves url and sha256 to each new release's sources
# (a pull request), so brew upgrade follows the releases.
class Blit < Formula
  desc "Fast IDE drawn on the GPU"
  homepage "https://github.com/ESiegman/blit"
  url "https://github.com/ESiegman/blit/archive/refs/tags/v0.3.0.tar.gz"
  sha256 "7486b4506d16a2565293d79e28e8da0112237bd4c96e246527e988ac435c9e9d"
  license "GPL-3.0-or-later"
  head "https://github.com/ESiegman/blit.git", branch: "main"

  depends_on "cmake" => :build
  depends_on "ninja" => :build
  depends_on "freetype"
  depends_on "gcc"
  depends_on :macos
  depends_on "sdl3"

  fails_with :clang do
    cause "blit is C++26, built with GCC (16 or later)"
  end

  # The Linux agents blit carries, as src/agent/agents.cmake names them
  # (src/agent/publish.sh --write keeps these in step with it): fetched by
  # brew, not by the configure.
  resource "agent-x86_64" do
    url "https://github.com/ESiegman/blit/releases/download/agents-de73b6a9f6ad6fdc/blit-agent-linux-x86_64"
    sha256 "4e67a5f12bc891e56dbfdf9fcf4b645342e30d93687b3430a1f337cded515171"
  end

  resource "agent-aarch64" do
    url "https://github.com/ESiegman/blit/releases/download/agents-de73b6a9f6ad6fdc/blit-agent-linux-aarch64"
    sha256 "c3193fdf637ae8cab517cdca9d75aa33d8a5007a9c3461f5cbb7a72be45d9f07"
  end

  resource "agent-armv7" do
    url "https://github.com/ESiegman/blit/releases/download/agents-de73b6a9f6ad6fdc/blit-agent-linux-armv7"
    sha256 "1b324a2e540c6b1a86a8c28bff113be964fd0147b8fcd109b8e5b3fec9471a09"
  end

  resource "agent-riscv64" do
    url "https://github.com/ESiegman/blit/releases/download/agents-de73b6a9f6ad6fdc/blit-agent-linux-riscv64"
    sha256 "7d29c45e4748d94e4a82befecce18695dc774123d6fa83f7d5e7f10cf1576310"
  end

  def install
    blit_version = build.head? ? "0.0.0" : version.to_s
    %w[x86_64 aarch64 armv7 riscv64].each do |arch|
      resource("agent-#{arch}").stage { (buildpath/"agents/bin").install "blit-agent-linux-#{arch}" }
    end
    system "cmake", "-S", ".", "-B", "build", "-G", "Ninja",
                    "-DCMAKE_CXX_COMPILER=#{ENV.cxx}",
                    "-DBLIT_NATIVE=OFF",
                    "-DBLIT_VERSION=#{blit_version}",
                    "-DBLIT_FETCH_AGENTS=OFF",
                    "-DBLIT_REQUIRE_AGENTS=ON",
                    *std_cmake_args
    system "cmake", "--build", "build"
    prefix.install "build/blit.app"
    bin.install_symlink prefix/"blit.app/Contents/MacOS/blit"
  end

  # Homebrew re-signs the program alone after it has fixed the program's
  # library paths, which leaves the bundle's seal (over Info.plist and the
  # icon) out of step with it: the bundle is signed again, whole.
  post_install_steps do
    run "/usr/bin/codesign", args:           ["--force", "--sign", "-", "{{prefix}}/blit.app"],
                             writable_paths: ["blit.app"],
                             writable_base:  :prefix
  end

  def caveats
    <<~EOS
      blit.app is in #{opt_prefix}. To have it in Launchpad, Spotlight and the Dock:
        ln -sf #{opt_prefix}/blit.app /Applications/blit.app
    EOS
  end

  test do
    assert_match "usage: blit", shell_output("#{bin}/blit --help")
  end
end
