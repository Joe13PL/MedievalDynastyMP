#!/bin/sh
# Puts the HTTPS update feed in place on the VPS (docs/releasing.md), as root, from a folder holding this file,
# mdmp-feed.py and the three units. Run it again after changing any of them; nothing is made twice.
#   sh install.sh ADDRESS WEBROOT
# ADDRESS: the VPS's public IP (the certificate is for it); WEBROOT: a folder served on TCP 80 there, where Let's
# Encrypt looks for its challenge (.well-known/acme-challenge/, made and removed by acme.sh).
set -eu
ADDRESS=${1:?the public IP address}
WEBROOT=${2:?the folder served on port 80}
HERE=$(cd "$(dirname "$0")" && pwd)
HOME_ACME=/var/lib/mdmp-feed/acme
TLS=/var/lib/mdmp-feed/tls

command -v acme.sh >/dev/null || DEBIAN_FRONTEND=noninteractive apt-get install -y -q acme.sh
id mdmp-feed >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin mdmp-feed
install -d -m 700 "$HOME_ACME"
install -d -m 750 -o root -g mdmp-feed "$TLS"
install -d -m 755 /opt/mdmp-feed
install -m 644 "$HERE/mdmp-feed.py" /opt/mdmp-feed/mdmp-feed.py
for unit in mdmp-feed.service mdmp-feed-renew.service mdmp-feed-renew.timer; do
    install -m 644 "$HERE/$unit" /etc/systemd/system/$unit
done

# a short-lived certificate for the address (Let's Encrypt gives an address no other kind), renewed after 3 days
if [ ! -f "$HOME_ACME/${ADDRESS}_ecc/fullchain.cer" ]; then
    acme.sh --home "$HOME_ACME" --issue --server letsencrypt -d "$ADDRESS" --cert-profile shortlived \
        --keylength ec-256 --days 3 -w "$WEBROOT"
fi
# the copies the feed reads: made first with their owner and rights, which acme.sh keeps when it writes them again
for file in key.pem fullchain.pem; do
    [ -f "$TLS/$file" ] || install -m 640 -o root -g mdmp-feed /dev/null "$TLS/$file"
done
acme.sh --home "$HOME_ACME" --install-cert -d "$ADDRESS" --ecc \
    --key-file "$TLS/key.pem" --fullchain-file "$TLS/fullchain.pem"

systemctl daemon-reload
systemctl enable --now mdmp-feed-renew.timer
systemctl enable mdmp-feed
systemctl restart mdmp-feed
sleep 1
systemctl --no-pager --lines 3 status mdmp-feed
