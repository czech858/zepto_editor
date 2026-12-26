{ stdenv, lib }:

stdenv.mkDerivation rec {
  pname = "zepto";
  version = "0.1.0";
  src = ../..;

  buildPhase = ''
    $CC -std=c99 -Wall -Wextra -pedantic -O2 -o zepto zepto.c
  '';

  installPhase = ''
    mkdir -p $out/bin $out/etc/zepto $out/share/applications $out/share/doc/zepto
    cp zepto $out/bin/
    cp zepto.conf $out/etc/zepto/zepto.conf
    cp packaging/linux/zepto.desktop $out/share/applications/
    cp README.md $out/share/doc/zepto/
  '';

  meta = with lib; {
    description = "Tiny portable monolithic TUI text editor";
    license = licenses.mit;
    platforms = platforms.unix;
    mainProgram = "zepto";
  };
}
