# Build context is the repository root:
#   docker build -f docker/Dockerfile -t voip_ranger .
FROM python:3.13-slim-bookworm AS builder
LABEL maintainer="Ihor Olkhovskyi <ihor.olkhovskyi@cern.ch>"

# pjsip version used when the pjproject submodule is not checked out
ARG PJSIP_VERSION=2.18

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        build-essential \
        libcurl4-openssl-dev \
        cmake \
        pkg-config \
        libasound2-dev \
        libssl-dev \
        libopus-dev \
        ca-certificates \
        git && \
    rm -rf /var/lib/apt/lists/*

COPY . /git/voip_ranger

RUN cd /git/voip_ranger && \
    if [ ! -x pjproject/configure ]; then \
        rm -rf pjproject && \
        git clone --depth 1 --branch ${PJSIP_VERSION} \
            https://github.com/pjsip/pjproject.git pjproject; \
    fi && \
    cd pjproject && \
    ./configure --disable-libwebrtc --disable-opencore-amr && \
    cp ../include/config_site.h pjlib/include/pj/config_site.h && \
    make dep && \
    make -j$(nproc) && \
    make install && \
    cd /git/voip_ranger && \
    cmake CMakeLists.txt && \
    make -j$(nproc)


FROM python:3.13-slim-bookworm
LABEL maintainer="Ihor Olkhovskyi <ihor.olkhovskyi@cern.ch>"

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        libcurl4 \
        libasound2 \
        libssl3 \
        libopus0 && \
    rm -rf /var/lib/apt/lists/*

COPY --from=builder /usr/local/lib/ /usr/local/lib/
COPY --from=builder /git/voip_ranger/voip_ranger /git/voip_ranger/voip_ranger
COPY --from=builder /git/voip_ranger/voice_ref_files /git/voip_ranger/voice_ref_files

RUN ldconfig && \
    ln -s /git/voip_ranger/voice_ref_files /voice_ref_files && \
    mkdir -p /xml /output

VOLUME ["/xml", "/output", "/voice_ref_files"]

COPY --chmod=755 docker/entry.sh /docker-entrypoint.sh
ENTRYPOINT ["/docker-entrypoint.sh"]
