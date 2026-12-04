# SPDX-License-Identifier: AGPL-3.0-only
ARG BUILD_FROM=python:3.12-alpine
FROM ${BUILD_FROM}

ARG OPT_REF=main
RUN apk add --no-cache git \
 && pip install --no-cache-dir \
      "openpawtrack @ git+https://github.com/ProgoX/OpenPawTrack@${OPT_REF}#subdirectory=server/core" \
 && apk del git

CMD ["python", "-m", "openpawtrack.ha_addon"]
