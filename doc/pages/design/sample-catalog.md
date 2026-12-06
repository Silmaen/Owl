# Sample catalog {#page-design-sample-catalog}

[TOC]

**Level:** Expert. **Read first:** [Sample games](sample-games.md), [Game export](game-export.md).

The [sample games](sample-games.md) are not in the Owl Nest packages: the CI publishes them on the delivery site
(`owl.argawaen.net`, the server of the packages and the runners), and Owl Nest browses them in its **Online Sample
Games** dialog. Each sample is offered twice: its sources, unpacked as a new project, and its game built for every
target. This page holds the contract between the three parties: the CI that writes and uploads the files, the site
that stores and serves them, and Owl Nest that reads them. All three exist; the site side is specified in
`doc/specs/sample-catalog.md` of the OwlDelivery repository (OwlDelivery 0.5.2), which adds its security rules.

```mermaid
flowchart LR
    CI[Nightly job sample-catalog] -->|PackageSamples| Files[Sources, built games, catalog.json]
    Files -->|PublishSamples, POST /api or /upload| Site[Delivery site]
    Site -->|GET /samples/version/catalog.json| Nest[Owl Nest]
    Site -->|GET files| Nest
    Site -->|samples page| Browser[Web browser]
```

## What exists

| Part      | Where                                                                                                                      |
|-----------|----------------------------------------------------------------------------------------------------------------------------|
| Packaging | `PackageSamples` (`ci/actions/package_samples.py`, `ci/utils/samples.py`): sources, one export per target, `catalog.json`  |
| Upload    | `PublishSamples` (`ci/actions/publish_samples.py`) through the upload client of `PublishPackage` (`ci/utils/publish.py`)   |
| Pipeline  | Nightly job `sample-catalog` (`ci/gitlab/nightly-jobs.yml`), its ▶ chain `ci/gitlab/chain-sample-catalog.yml`              |
| Client    | `nest::fetchSampleCatalog`, `nest::installSampleSource`, `nest::downloadSampleFile` (`SampleCatalog.h`)                    |
| Download  | `nest::packaging::downloadToFile` (`packaging/Download.h`): `http://`, `https://` and `file://`, shared with `RunnerStore` |
| Dialog    | `panel::SampleCatalogDialog`, opened from the File screen and the `file.onlineSamples` action                              |
| Site      | OwlDelivery: type `s` revisions, catalog switch, `/samples/` files (nginx) and pages (`samples_utils.py`)                  |

## Files of a sample

| Target          | File                                                 | Content                                            |
|-----------------|------------------------------------------------------|----------------------------------------------------|
| `source`        | `OwlSample-<id>-<version>-<hash>-source.tar.gz`      | The project folder `samples/<id>/` under `<id>/`   |
| `linux-x64`     | `OwlSample-<id>-<version>-<hash>-linux-x64.tar.gz`   | The portable archive the Linux export writes       |
| `linux-arm64`   | `OwlSample-<id>-<version>-<hash>-linux-arm64.tar.gz` | Same, arm64                                        |
| `windows-x64`   | `OwlSample-<id>-<version>-<hash>-windows-x64.zip`    | The zip the Windows export writes                  |
| `android-arm64` | `OwlSample-<id>-<version>-<hash>-android-arm64.apk`  | The APK, signed with the debug key                 |
| `web`           | `OwlSample-<id>-<version>-<hash>-web.tar.gz`         | The Web game folder (`index.html`, script, module) |

- The games are exported by the Owl Nest of the Linux x64 package of the same commit, on the runners of that commit:
  what a user would export.
- A target whose runner is missing is left out of the catalog only in a rehearsal (`--partial`); on `main` it fails
  the job.
- The source archive is deterministic (sorted members, no owner, no date) and leaves out the caches (`cache/`,
  `.cache/`).
- The name, level, description and images of a sample come from its user page `doc/pages/sample_<id>.md` (its title,
  the `**Level:**` line, the first paragraph, the screenshots); a sample without a page takes its `owl_project.yml`.

## URL layout {#sample-catalog-urls}

Everything of an engine version lives under `/samples/<version>/`, which the CI output folder reproduces:

```
/samples/                                   web page: every version with a catalog, newest release first
/samples/<version>/                         web page: the samples of that version
/samples/<version>/catalog.json             the catalog Owl Nest reads
/samples/<version>/images/<id>/<name>.png   thumbnails and screenshots
/samples/<version>/<hash>/<file>            sources and built games of the commit <hash>
/samples/latest/catalog.json                302 to the catalog of the newest stable version that has one
```

- Owl Nest asks for `<server>/samples/<its version>/catalog.json`; `<server>` is the **runner server** of the editor
  settings (`https://owl.argawaen.net` by default), so a mirror serving the same paths replaces the site, a `file://`
  folder included.
- Addresses inside the catalog are exactly `<hash>/<file>` and `images/<id>/<name>.png`, relative to `catalog.json`:
  a mirror or a CDN copies the folder as it is.
- The catalog of a version is replaced by each nightly of `main`; a catalog names only the files of its own CI run.

## Manifest schema {#sample-catalog-schema}

`catalog.json`, UTF-8 JSON:

```json
{
  "schema": 1,
  "engineVersion": "0.9.0",
  "hash": "abcdef1",
  "date": "2026-12-05T02:14:00",
  "samples": [
    {
      "id": "breakout",
      "name": "Breakout",
      "description": "A Breakout and Arkanoid game: five levels on one screen, ...",
      "level": "Beginner",
      "thumbnail": "images/breakout/breakout_title.png",
      "screenshots": ["images/breakout/breakout_title.png", "images/breakout/breakout.png"],
      "source": {"file": "OwlSample-breakout-0.9.0-abcdef1-source.tar.gz",
                 "url": "abcdef1/OwlSample-breakout-0.9.0-abcdef1-source.tar.gz",
                 "size": 2781934, "sha256": "<64 hex>"},
      "platforms": {
        "linux-x64": {"file": "...", "url": "...", "size": 0, "sha256": "..."},
        "web": {"file": "...", "url": "...", "size": 0, "sha256": "..."}
      }
    }
  ]
}
```

| Key                     | Rule                                                                                                   |
|-------------------------|--------------------------------------------------------------------------------------------------------|
| `schema`                | `1`. Owl Nest reads up to `g_sampleCatalogSchema` (1) and refuses a newer one; the site accepts only 1 |
| `engineVersion`, `hash` | The version and abbreviated commit of the build, equal to the `branch` and `hash` of the push          |
| `samples[].id`          | Unique, `^[a-z0-9_-]{1,32}$` (the sample folder); `PackageSamples` leaves out a folder that is not     |
| `name`                  | A non-empty text: the page title, else the project name                                                |
| `level`, `description`  | Texts, empty for a sample without a documentation page; the site shows all three as plain text         |
| `thumbnail`             | Absent when the sample has no image; otherwise, as `screenshots`, images of the bundle                 |
| `source`, `platforms.*` | `url`, `file` (the pushed name), `size` and a 64-digit `sha256`; a file missing one is left out        |
| `platforms` keys        | `linux-x64`, `linux-arm64`, `windows-x64`, `android-arm64`, `web`                                      |

- Images are the PNG screenshots of the sample page whose name matches `^[a-z0-9_-]+\.png$`.
- A new schema is a new revision of the site spec, not a mechanism of the site: Owl Nest of the old schema then shows
  "The sample catalog needs a newer Owl Nest".
- The catalog is at most 4 MB (`g_sampleCatalogMaxSize`).

## Upload API {#sample-catalog-upload}

The CI uses the upload of the packages unchanged (`push_revision` of `ci/utils/publish.py`): a multipart `POST` with
HTTP basic authentication (the CI account `OWL_DEPLOY_LOGIN`, password `OWL_DEPLOY_PASSWORD`, a masked CI variable),
to the `https://` URL, `/api` below 100 MB and `/upload` (nginx upload module, fields also in the query string) above.

| Field         | Value for a sample file | Value for the catalog                        |
|---------------|-------------------------|----------------------------------------------|
| `action`      | `push`                  | `push`                                       |
| `rev_type`    | `s` (sample)            | `s`                                          |
| `branch`      | engine version          | engine version                               |
| `hash`        | abbreviated commit      | the same commit as its sample files          |
| `name`        | `Sample <id>`           | `Sample catalog`                             |
| `flavor_name` | `source` or the target  | `catalog`                                    |
| `date`        | ISO date                | ISO date                                     |
| `package`     | the file                | `OwlSamples-<version>-<hash>-catalog.tar.gz` |

- The site answers `200` for a stored file (a push of the same file replaces it) and `406` for any refusal, the reason
  in the text; `push_revision` fails the job on anything but `200` and logs the reason.
- The catalog bundle (`catalog.json` and `images/`) is pushed last. The site checks it and every file it names, then
  switches the published catalog at once; a failed check keeps the previous catalog and answers `406` with the missing
  or differing files.
- `PackageSamples` after writing the catalog, and `PublishSamples` before sending anything, apply the checks of the
  site (`site_errors` in `ci/utils/samples.py`): ids, names, texts, platforms, bundle members, at most 1 000 members
  and 64 MB, a 4 MB catalog, PNG images at most 4096 pixels a side. `PublishSamples` also checks each file against the
  catalog by size and SHA-256.

## Site side {#sample-catalog-site}

The site implements `doc/specs/sample-catalog.md` of the OwlDelivery repository: storage, catalog switch, deletion
guard, nginx locations, web pages, clean-up and security rules. What the engine relies on:

- **Retention**: a released version keeps everything, forever; a development version keeps the files of its current
  catalog and of the one before it (a download started before a switch finishes), cleaned at each switch.
- **Caching**: sample files and images `public, max-age=3600` (a CI rerun replaces a file under the same name),
  `catalog.json` `no-cache`; the Owl Nest checks size and SHA-256 itself.
- **Web page**: one card per sample with a download button per platform and one for the sources, the SHA-256 under
  each. No **Play** button: a playable Web build needs its own origin first, never the site's.
- **Deletion**: a file named by the published catalog cannot be deleted; deleting the catalog revision withdraws the
  catalog of its version and frees its files.
- Requests of Owl Nest carry the user agent `OwlNest/X.Y.Z`; a mirror fetching with a script authenticates.

## Compatibility rules {#sample-catalog-compatibility}

- Owl Nest asks only for the catalog of its own version: the built games of that version match the runners it exports
  with, and the sources match its formats. A version without a catalog shows "The server has no sample catalog or
  file for this version of Owl Nest".
- Sources open when the sample is not newer than Owl Nest and in its release line: same major and minor before 1.0,
  same major from 1.0 (`nest::isSourceCompatible`). An older project of the line is upgraded when opened, as any
  project.
- A built game is standalone: any platform can be downloaded from any Owl Nest host, whatever the version.
- The catalog schema is checked first: a newer schema is refused with its own message, never read in part.

## Client behaviour {#sample-catalog-client}

- Every download goes to `<file>.part`, renamed when complete, then checked (size and SHA-256); a file that differs is
  removed. A cancelled or failed download leaves nothing behind.
- The sources unpack through a hidden folder beside the destination (`.<name>.download/`), moved into place only when
  the archive holds exactly one project (`owl_project.yml`); the destination must be missing or empty.
- Thumbnails are cached in the user folder (`sample_catalog/<version>/<id>.png`), fetched after the catalog.
- Errors are named for the user: offline (no connection, refused, timed out), unavailable (HTTP error), newer schema,
  checksum mismatch, destination not empty, archive without a project; the dialog offers **Retry** for the catalog.
- The tests fetch from `file://` fixtures and a loopback `httplib::Server` (`owlnest_tests/SampleCatalog_test.cpp`),
  never from the network.
