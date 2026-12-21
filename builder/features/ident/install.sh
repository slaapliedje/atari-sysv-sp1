# ident: /etc/opt/sp1/build names the build (an older patcher: /etc/asvbuild)
{
	echo "built `date` by asvbuild"
	echo features: `cat $REL/features.list`
	echo "base: `uname -s -r -v`"
} > /etc/opt/sp1/build
chmod 644 /etc/opt/sp1/build
rm -f /etc/asvbuild
cat /etc/opt/sp1/build
