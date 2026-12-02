# apkg: sp1's set-up script with the PC-built amixify, then the catalog
cd $FEAT/payload || exit 1
chmod 755 amixify apkg-pkgadd apkg-pkgrm
set -- `cat names`
sh apkg-setup.sh $1 $2 || exit 1
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
cat /etc/apkg.conf
apkg update || { echo "apkg update failed (is the network up?)"; exit 1; }
apkg list | head -5
