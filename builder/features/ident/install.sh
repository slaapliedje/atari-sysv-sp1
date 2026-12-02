# ident: /etc/asvbuild names the build
{
	echo "built `date` by asvbuild"
	echo features: `cat $REL/features.list`
	echo "base: `uname -s -r -v`"
} > /etc/asvbuild
chmod 644 /etc/asvbuild
cat /etc/asvbuild
