# CI Cache Servers {#page-ci-cache-servers}

[TOC]

Two small servers let the [CI runners](continuous_integration.md) share what they have already computed. Both are
optional: without them each runner keeps its caches to itself, and a server that stops only makes the jobs slower.

| Server                  | Port | What it shares                                                                    | Without it                                  |
|-------------------------|------|-----------------------------------------------------------------------------------|---------------------------------------------|
| `ccache` (bazel-remote) | 8380 | The compiled objects                                                              | A runner compiles what another one compiled |
| `s3` (Garage)           | 3900 | The GitLab `cache:` archives: Poetry, cooked assets, shaders, clang-tidy verdicts | They stay on the runner that made them      |

The Conan binaries have their own server, set by `OWL_CONAN_CACHE_URL` ([Runners and secrets](continuous_integration.md#ci-runners)).

## Requirements

- A Linux machine that every runner reaches, always on, with Docker and its `compose` plugin and `openssl`. It can be
  a runner, or the machine of the Conan server.
- Disk: 150 GiB for the objects (a bound, chosen below) and about 10 GiB for the archives, on an SSD if possible.
- A wired network of 1 Gb/s. The ports 8380 and 3900 stay **closed to the Internet**: the traffic is plain HTTP.

## Start the servers

1. Copy the folder `ci/cache_server/` of the repository to the machine, for instance in `/srv/owl-ci-cache`.
2. Write the configuration, with the address of the machine on the local network and the size of the object cache in GiB:

   ```bash
   cd /srv/owl-ci-cache
   ./setup.sh 192.168.1.10 150
   ```

   It makes the passwords, writes them in `.env` and `config/` (readable by you alone), and prints the two blocks to
   copy in the next sections. Run again, it prints them again and changes nothing.
3. Start:

   ```bash
   docker compose up -d
   docker compose ps
   ```

   Both services are `Up`, and start again with the machine.
4. Check from a runner; the answer is `401`, the server asking for its password:

   ```bash
   curl -s -o /dev/null -w '%{http_code}\n' http://192.168.1.10:8380/status
   ```

## Connect the compiled objects

In GitLab, *Settings > CI/CD > Variables* of the project, add the variable `CCACHE_REMOTE_STORAGE` with the value
printed by `setup.sh`:

- **Visibility** masked, since it holds the password;
- **Protect variable** off, otherwise the merge requests do not receive it;
- **Expand variable reference** off, otherwise GitLab refuses to mask its characters.

ccache reads it by itself, nothing changes on the runners. Each runner keeps its own ccache, and asks the server only
for what it lacks.

## Connect the GitLab caches

On **every** runner, Linux and Windows, edit `config.toml` (`/etc/gitlab-runner/config.toml`, or the folder mounted
there when the runner itself runs in Docker) and put the block printed by `setup.sh` in its `[[runners]]` section,
replacing the `[runners.cache]` already there. The runner reads the file again by itself.

The log of the next job no longer says `No URL provided, cache will not be uploaded to shared cache server`.

## Check the gain

The first pipeline fills the servers: it compiles everything once. From the second one, each build job prints its
ccache counters after the build:

| Counter                | Meaning                                                                    |
|------------------------|----------------------------------------------------------------------------|
| `remote_storage_hit`   | Objects another runner had compiled                                        |
| `remote_storage_miss`  | Objects nobody had                                                         |
| `remote_storage_error` | Server unreachable or password refused: check the address and the variable |

Two runners share an object only when the compile commands are the same, paths included:

- **Linux**: they are. The sources are always in `/builds/<group>/<project>`, and a Conan package built by a job is
  taken back from the Conan server, whose folder names are the same everywhere (`conan/built_list.py`).
- **Windows**: the folder of the sources holds the identifier of the runner, so each Windows runner only finds its own
  objects.

## Maintenance

| Need                         | Command, in the folder of the servers                                                         |
|------------------------------|-----------------------------------------------------------------------------------------------|
| Size and number of objects   | `source .env; curl -s -u "owl:$OWL_CCACHE_PASSWORD" http://$OWL_CACHE_BIND:8380/status`       |
| Change the size of the cache | Edit `OWL_CCACHE_GIB` in `.env`, then `docker compose up -d`                                  |
| Logs                         | `docker compose logs --tail 50`                                                               |
| Empty both caches            | `docker compose down`, delete `data/`, `mkdir -p data/ccache data/s3`, `docker compose up -d` |
| New passwords                | `docker compose down`, delete `.env`, `config/` and `data/`, then `setup.sh` again            |
| Stop using the servers       | Delete the GitLab variable and the `[runners.cache]` blocks                                   |

The object cache evicts the least recently used entries once full. The archives do not pile up: each job overwrites
its own. Nothing here needs a backup.

Every job that holds the variable can write in the cache, and the others trust what they read there: give it only to
projects whose merge requests you trust.
