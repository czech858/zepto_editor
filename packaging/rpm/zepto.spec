Name:           zepto
Version:        %{?version}%{!?version:0.1.0}
Release:        1%{?dist}
Summary:        Tiny portable monolithic TUI text editor

License:        MIT
URL:            https://example.invalid/zepto
Source0:        %{name}-%{version}-src.tar.gz

BuildRequires:  gcc
BuildRequires:  make

%description
Zepto is a single-file C TUI editor with save/load/find/replace/grep,
raw-byte encoding-safe file I/O, and configurable keybindings via zepto.conf.

%prep
%setup -q

%build
%{__cc} -std=c99 -Wall -Wextra -pedantic -O2 -o zepto zepto.c

%install
mkdir -p %{buildroot}%{_bindir}
mkdir -p %{buildroot}%{_sysconfdir}/zepto
mkdir -p %{buildroot}%{_datadir}/applications
mkdir -p %{buildroot}%{_docdir}/zepto
install -m 0755 zepto %{buildroot}%{_bindir}/zepto
install -m 0644 zepto.conf %{buildroot}%{_sysconfdir}/zepto/zepto.conf
install -m 0644 packaging/linux/zepto.desktop %{buildroot}%{_datadir}/applications/zepto.desktop
install -m 0644 README.md %{buildroot}%{_docdir}/zepto/README.md
mkdir -p %{buildroot}%{_mandir}/man1
install -m 0644 docs/zepto.1 %{buildroot}%{_mandir}/man1/zepto.1

%files
%{_bindir}/zepto
%config(noreplace) %{_sysconfdir}/zepto/zepto.conf
%{_datadir}/applications/zepto.desktop
%doc %{_docdir}/zepto/README.md
%{_mandir}/man1/zepto.1*

%changelog
* Sat Dec 26 2026 Zepto Maintainer <zepto@example.com> - 0.1.0-1
- Initial package
