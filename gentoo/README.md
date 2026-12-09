# OMNISIGHT Gentoo overlay

A small ebuild repository with `net-analyzer/omnisight`.

## Add it

Clone the source and point a local repo at its `gentoo/` folder:

```
git clone https://github.com/mtbsam150817-coder/omnisight.git /var/db/repos/omnisight-src
```

`/etc/portage/repos.conf/omnisight.conf`:

```
[omnisight]
location = /var/db/repos/omnisight-src/gentoo
```

Update it with `git -C /var/db/repos/omnisight-src pull`.

## Install

The live ebuild has no keywords, so accept it first:

```
echo 'net-analyzer/omnisight **' >> /etc/portage/package.accept_keywords/omnisight
echo 'net-analyzer/omnisight webp' >> /etc/portage/package.use/omnisight
emerge -av net-analyzer/omnisight
```
