# Built from a finished package by `tools/bf package --image`. Nothing is compiled or downloaded here.
FROM python:3.12-slim-trixie@sha256:df5f432ededef71dda688441d1e57f631b2427541ac6cce5cf65da41745d3f76 AS check
COPY release /opt/bookforge
COPY site-packages /opt/site-packages
# The timing binaries stay out: a container is not a place to time native code.
RUN cd /opt/bookforge && sha256sum --quiet --check SHA256SUMS && rm -rf build/forge \
    && PYTHONPATH=/opt/site-packages python tools/bf --version && mkdir -p /state/artifacts /state/data

FROM python:3.12-slim-trixie@sha256:df5f432ededef71dda688441d1e57f631b2427541ac6cce5cf65da41745d3f76
COPY --from=check /opt/site-packages /opt/site-packages
COPY --from=check /opt/bookforge /opt/bookforge
# Everything above belongs to root. Only this directory may be written, and compose mounts a volume over it.
COPY --from=check --chown=10001:10001 /state /state
ENV PYTHONPATH=/opt/site-packages PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1 BF_CONTAINER=1 BF_STATE=/state
WORKDIR /opt/bookforge
USER 10001:10001
STOPSIGNAL SIGTERM
ENTRYPOINT ["python", "/opt/bookforge/tools/bf"]
CMD ["--help"]
