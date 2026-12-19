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
# the engine counts a package's room on / although /opt/amix is on /home:
# no space check (CDE: "the / filesystem has 45810 free blocks, the
# installation requires 75038")
if [ -f /var/apkg/admin ]; then
	sed 's/^space=.*/space=nocheck/' /var/apkg/admin > /tmp/admin.new && cp /tmp/admin.new /var/apkg/admin && rm -f /tmp/admin.new
	grep '^space=' /var/apkg/admin > /dev/null || echo space=nocheck >> /var/apkg/admin
fi
if [ "$amix_base_stub" = yes ] && [ ! -d /var/sadm/pkg/amxbase ]; then
	mkdir /var/sadm/pkg/amxbase || exit 1
	printf 'PKG=amxbase\nNAME=amix-base stub: Atari System V provides the base system (asvbuild)\nVERSION=1.0-41\nARCH=Amiga\nCATEGORY=system\n' > /var/sadm/pkg/amxbase/pkginfo
fi
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
grep -v '^#' /etc/apkg.conf | grep .
# what the network looks like from here, in the log before the one step
# that needs it: a build that sits in "apkg update" then shows why
echo "== network before apkg update: `date`"
cat /etc/resolv.conf 2>/dev/null
netstat -rn 2>/dev/null | egrep 'default|^Destination'
gw=`netstat -rn 2>/dev/null | awk '$1 == "default" { print $2; exit }'`
ns=`awk '$1 == "nameserver" { print $2; exit }' /etc/resolv.conf 2>/dev/null`
for h in $gw $ns; do /usr/sbin/ping $h 5 2>&1; done
echo "== apkg update: `date`"
apkg update || { echo "apkg update failed (is the network up?) `date`"; exit 1; }
echo "== apkg update done: `date`"
apkg list | head -5
