#!/bin/bash
# Builds the registration service on its server from this folder, installs and restarts it.
# Adds one nginx site of its own and changes nothing else on that machine. Usage: deploy/deploy.sh [ssh options...]
# First-time setup: install libsqlite3-dev, then get a certificate with
#   certbot certonly --webroot -w /var/www/html -d registration.zestdeck.com \
#     --deploy-hook "systemctl reload nginx"
set -euo pipefail
cd "$(dirname "$0")/.."
HOST=root@registration.zestdeck.com
POSTGRES=16.16 PSUM=3e930f3366f675ab26e873d16201201f8e9b6d9bc13686e4465380271145ea2d
OPENSSL=3.5.10 SUM=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git ls-files -co --exclude-standard | grep -v '^apple' | COPYFILE_DISABLE=1 tar czf "$T/zest-src.tar.gz" -T -
cp deploy/build.sh "$T/zest-build.sh"; cp deploy/zest-registration.service deploy/zest-registration.nginx "$T/"
scp -q "$@" "$T"/* "$HOST:/run/"
ssh -T "$@" -o ServerAliveInterval=20 "$HOST" bash -s -- "$OPENSSL" "$SUM" "$POSTGRES" "$PSUM" <<'R'
set -e
chmod 644 /run/zest-src.tar.gz /run/zest-build.sh
# A throwaway user, limited to one processor so other sites are not slowed.
systemd-run -q --wait --collect --unit=zest-build -p DynamicUser=yes -p CacheDirectory=zest-build -p CPUQuota=100% -p MemoryMax=1500M \
  -p Nice=19 -p IOSchedulingClass=idle /bin/bash /run/zest-build.sh "$1" "$2" "$3" "$4" || { journalctl -u zest-build -n 40 --no-pager -o cat; exit 1; }
install -D -m 755 /var/cache/private/zest-build/build/zest-registration /opt/zest-registration/zest-registration.new
mv /opt/zest-registration/zest-registration.new /opt/zest-registration/zest-registration
install -m 644 /run/zest-registration.service /etc/systemd/system/zest-registration.service
[ -e /etc/zest-registration.env ] || install -m 600 /dev/null /etc/zest-registration.env
systemctl daemon-reload; systemctl enable -q zest-registration; systemctl restart zest-registration; sleep 1
systemctl is-active zest-registration
SITE=/etc/nginx/sites-available/zest-registration LINK=/etc/nginx/sites-enabled/zest-registration
if ! cmp -s /run/zest-registration.nginx $SITE || [ ! -e $LINK ]; then
  [ ! -e $SITE ] || cp $SITE /run/zest-registration.nginx.old
  install -m 644 /run/zest-registration.nginx $SITE; ln -sfn $SITE $LINK
  if nginx -t; then systemctl reload nginx; else  # put things back as they were
    if [ -e /run/zest-registration.nginx.old ]; then mv /run/zest-registration.nginx.old $SITE; else rm -f $LINK $SITE; fi
    echo 'nginx refused the new site; not reloaded'; exit 1
  fi
fi
rm -f /run/zest-src.tar.gz /run/zest-build.sh /run/zest-registration.{service,nginx,nginx.old}
journalctl -u zest-registration -n 3 --no-pager -o cat
R
