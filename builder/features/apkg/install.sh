# apkg: sp1's set-up script with the PC-built amixify, then the catalog
cd $FEAT/payload || exit 1
. ./options
chmod 755 amixify apkg-pkgadd apkg-pkgrm
# the room is on /home: /opt/amix, apkg's cache (and so its catalog), the
# hook's unpacking space
for d in /home/opt /home/opt/amix /home/tmp /home/apkg; do [ -d $d ] || mkdir $d || exit 1; done
chmod 1777 /home/tmp
[ -d /opt/amix ] || ln -s /home/opt/amix /opt/amix || exit 1
set -- `cat names`
sh apkg-setup.sh $1 $2 || exit 1
sed 's|^cachedir=.*|cachedir=/home/apkg/cache|' /etc/apkg.conf > /tmp/apkg.conf.new && cp /tmp/apkg.conf.new /etc/apkg.conf && rm -f /tmp/apkg.conf.new
cp apkg.allow /etc/apkg.allow && chmod 644 /etc/apkg.allow || exit 1
if [ "$amix_base_stub" = yes ] && [ ! -d /var/sadm/pkg/amxbase ]; then
	mkdir /var/sadm/pkg/amxbase || exit 1
	printf 'PKG=amxbase\nNAME=amix-base stub: Atari System V provides the base system (asvbuild)\nVERSION=1.0-41\nARCH=Amiga\nCATEGORY=system\n' > /var/sadm/pkg/amxbase/pkginfo
fi
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
grep -v '^#' /etc/apkg.conf | grep .
apkg update || { echo "apkg update failed (is the network up?)"; exit 1; }
apkg list | head -5
