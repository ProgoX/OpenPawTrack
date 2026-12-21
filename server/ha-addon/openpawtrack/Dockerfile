# SPDX-License-Identifier: AGPL-3.0-only
FROM python:3.12-alpine

ARG OPT_REF=main
# Set by the Supervisor; a new version makes Docker fetch the code again.
ARG BUILD_VERSION
RUN apk add --no-cache git \
 && pip install --no-cache-dir \
      "openpawtrack @ git+https://github.com/ProgoX/OpenPawTrack@${OPT_REF}#subdirectory=server/core" \
 && apk del git

CMD ["python", "-m", "openpawtrack.ha_addon"]
