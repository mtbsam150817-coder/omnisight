# Copyright 2026
# Distributed under the terms of the GNU General Public License v3

EAPI=8

inherit git-r3 optfeature toolchain-funcs xdg

DESCRIPTION="Open-source intelligence (OSINT) desktop app and console toolkit"
HOMEPAGE="https://github.com/mtbsam150817-coder/omnisight"
EGIT_REPO_URI="https://github.com/mtbsam150817-coder/omnisight.git"

# GPL-3 for ReconX; MIT for the vendored nlohmann/json, stb_image and the
# Sherlock/Maigret site databases.
LICENSE="GPL-3 MIT"
SLOT="0"
IUSE="webp"

DEPEND="
	dev-libs/openssl:=
	net-misc/curl[ssl]
	webp? ( media-libs/libwebp:= )
"
RDEPEND="${DEPEND}"
BDEPEND="virtual/pkgconfig"

omni_make() {
	emake \
		CXX="$(tc-getCXX)" \
		PKG_CONFIG="$(tc-getPKG_CONFIG)" \
		CXXFLAGS="${CXXFLAGS}" \
		LDFLAGS="${LDFLAGS}" \
		PREFIX="${EPREFIX}/usr" \
		DOCDIR="${EPREFIX}/usr/share/doc/${PF}" \
		WEBP=$(usex webp 1 0) \
		"$@"
}

src_compile() {
	omni_make
}

src_install() {
	omni_make DESTDIR="${D}" install
}

pkg_postinst() {
	xdg_pkg_postinst

	optfeature "the port scanner's nmap mode" net-analyzer/nmap
	optfeature "the packet capture view (enable USE=sharkd)" "net-analyzer/wireshark[sharkd]"
	optfeature "the Python OSINT tools set up by the installer" dev-lang/python dev-vcs/git
	optfeature "God's Eye View (needs npm)" "net-libs/nodejs[npm]"
	optfeature "copying to the clipboard" gui-apps/wl-clipboard x11-misc/xclip x11-misc/xsel
	optfeature "the desktop window (otherwise your default browser is used)" www-client/chromium www-client/google-chrome www-client/microsoft-edge

	elog "ReconX opens its desktop window when a display is available; run 'reconx --cli'"
	elog "for the console. Data lives in ~/.local/share/reconx (or \$RECONX_HOME)."
	elog "Run ${EPREFIX}/usr/share/reconx/install.sh, or use Tools > Install all tools"
	elog "in the app, to set up the optional external tools."
	elog "Packet capture needs your user in the 'pcap' group (wireshark[pcap])."
}
