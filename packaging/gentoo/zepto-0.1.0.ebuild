EAPI=8

DESCRIPTION="Tiny portable monolithic TUI text editor"
HOMEPAGE="https://example.invalid/zepto"
SRC_URI="zepto-${PV}-src.tar.gz"
LICENSE="MIT"
SLOT="0"
KEYWORDS="~amd64 ~arm64 ~arm"
IUSE=""

DEPEND=""
RDEPEND=""

S="${WORKDIR}/zepto-${PV}"

src_compile() {
	$(tc-getCC) -std=c99 -Wall -Wextra -pedantic ${CFLAGS} -o zepto zepto.c ${LDFLAGS}
}

src_install() {
	dobin zepto
	insinto /etc/zepto
	doins zepto.conf
	domenu packaging/linux/zepto.desktop
	dodoc README.md
}
