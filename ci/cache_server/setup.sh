#!/usr/bin/env bash
# Write the configuration and the secrets of the cache servers next to this script, once, then print what GitLab and
# the runners need. Running it again only prints. See doc/pages/ci_cache_servers.md.
#
# Usage: ./setup.sh <address of this machine on the LAN> [size of the compiled object cache, GiB, default 150]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

if [[ $# -lt 1 ]]; then
	sed -n '2,5s/^# \{0,1\}//p' "$0"
	exit 1
fi
address="$1"
size="${2:-150}"
umask 077

if [[ ! -f .env ]]; then
	mkdir -p config data/ccache data/s3
	password="$(openssl rand -hex 24)"
	printf 'owl:%s\n' "$(openssl passwd -apr1 -stdin <<<"${password}")" >config/htpasswd
	cat >config/garage.toml <<TOML
metadata_dir = "/data/meta"
data_dir = "/data/blocks"
db_engine = "sqlite"
replication_factor = 1
rpc_bind_addr = "127.0.0.1:3901"
rpc_public_addr = "127.0.0.1:3901"
rpc_secret = "$(openssl rand -hex 32)"

[s3_api]
s3_region = "garage"
api_bind_addr = "0.0.0.0:3900"
TOML
	cat >.env <<ENV
OWL_CACHE_BIND=${address}
OWL_CACHE_UID=$(id -u)
OWL_CACHE_GID=$(id -g)
OWL_CCACHE_GIB=${size}
OWL_CCACHE_PASSWORD=${password}
OWL_S3_ACCESS_KEY=GK$(openssl rand -hex 12)
OWL_S3_SECRET_KEY=$(openssl rand -hex 32)
ENV
fi
# shellcheck disable=SC1091
source .env

cat <<TEXT
GitLab, Settings > CI/CD > Variables: masked, not protected, "Expand variable reference" off
  Key    CCACHE_REMOTE_STORAGE
  Value  http://owl:${OWL_CCACHE_PASSWORD}@${OWL_CACHE_BIND}:8380|layout=bazel

config.toml of every runner, in its [[runners]] section
  [runners.cache]
    Type = "s3"
    Path = "owl"
    Shared = true
    [runners.cache.s3]
      ServerAddress = "${OWL_CACHE_BIND}:3900"
      Insecure = true
      PathStyle = true
      AccessKey = "${OWL_S3_ACCESS_KEY}"
      SecretKey = "${OWL_S3_SECRET_KEY}"
      BucketName = "gitlab-cache"
      BucketLocation = "garage"
TEXT
