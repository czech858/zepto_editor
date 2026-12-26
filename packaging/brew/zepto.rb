class Zepto < Formula
  desc "Tiny portable monolithic TUI text editor"
  homepage "https://example.invalid/zepto"
  url "https://example.invalid/zepto-0.1.0-src.tar.gz"
  sha256 "REPLACE_WITH_SHA256"
  license "MIT"

  def install
    system ENV.cc, "-std=c99", "-Wall", "-Wextra", "-pedantic", "-O2", "-o", "zepto", "zepto.c"
    bin.install "zepto"
    etc.install "zepto.conf" => "zepto/zepto.conf"
    share.install "packaging/linux/zepto.desktop"
    doc.install "README.md"
  end

  test do
    assert_match "zepto", shell_output("#{bin}/zepto --version 2>&1", 0)
  end
end
