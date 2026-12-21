# v6.x not yet supported - https://github.com/micropython/micropython/pull/19725
# TODO once supported
FROM docker.io/espressif/idf:v5.5.2 AS build-fw
WORKDIR /usr/local/app

RUN apt-get update && apt-get -y upgrade

ENV IDF_PATH_FORCE=1

RUN git clone --branch v1.29.0 --depth 1 https://github.com/micropython/micropython.git
WORKDIR /usr/local/app/micropython

# https://github.com/micropython/micropython/blob/v1.29.0/ports/esp32/README.md#building-the-firmware
RUN make -C mpy-cross
WORKDIR /usr/local/app/micropython/ports/esp32
RUN . /opt/esp/idf/export.sh && make submodules

# assert IDF version matches the version used for official release/download
RUN git diff -a --exit-code HEAD .

######################
# CUSTOM BUILD START #
######################

# disable Bluetooth to save DRAM
# -170_796 B flash
# -29_244 B IRAM
# -15_272 B DRAM (-55_124 B measured, "idf.py size" does not count CONFIG_BTDM_RESERVE_DRAM memory segment)
# https://github.com/orgs/micropython/discussions/19987#discussioncomment-19794068
RUN sed "/boards\/sdkconfig.ble/d" -i boards/mpconfigboard_esp32_common.cmake \
    && echo '#define MICROPY_PY_BLUETOOTH (0)' >> boards/ESP32_GENERIC/mpconfigboard.h

# disable IPv6 support
# -30_608 B flash
# -0 B IRAM
# -1584 B DRAM
RUN echo 'CONFIG_LWIP_IPV6=n' >> boards/sdkconfig.base

# disable mDNS
# -33_596 B flash
# -0 B IRAM
# -1_968 B DRAM
# -1 FreeRTOS task TODO verify
RUN echo '#define MICROPY_HW_ENABLE_MDNS_QUERIES (0)' >> boards/ESP32_GENERIC/mpconfigboard.h \
    && echo '#define MICROPY_HW_ENABLE_MDNS_RESPONDER (0)' >> boards/ESP32_GENERIC/mpconfigboard.h

# allow listing ESP-IDF/FreeRTOS tasks
# https://docs.micropython.org/en/v1.29.0/library/esp32.html#esp32.idf_task_info
# +196 B flash
# +1860 B IRAM
# +408 B DRAM
#RUN echo 'CONFIG_FREERTOS_USE_TRACE_FACILITY=y' >> boards/sdkconfig.base \
#    && echo 'CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS=y' >> boards/sdkconfig.base \
#    && echo 'CONFIG_FREERTOS_VTASKLIST_INCLUDE_COREID=y' >> boards/sdkconfig.base

# enable C asserts
RUN sed -E "s/(CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_DISABLE=)y/\1n/" -i boards/sdkconfig.base

# DEBUG malloc 1/2
COPY dwrap.patch .
RUN git apply dwrap.patch
COPY dwrap_raw_print.h .
COPY dwrap_raw_print.c .
COPY dwrap_backtrace.h .
COPY dwrap_backtrace.c .
COPY dwrap_wrap_noop.c dwrap_wrap.c

# TODO decide if this is wanted, probably storing the log in memory might be better
RUN echo 'CONFIG_ESP_IPC_TASK_STACK_SIZE=1792' >> boards/sdkconfig.base

# path Micropython to boot from cloud
# +400 B flash
# +0 B IRAM
# +0 B DRAM
#COPY boot.py .
#RUN sed "/webrepl.start()/r boot.py" -i modules/inisetup.py

# display patches
RUN git diff -a HEAD .

####################
# CUSTOM BUILD END #
####################

RUN . /opt/esp/idf/export.sh && make BOARD=ESP32_GENERIC BOARD_VARIANT=""

# DEBUG malloc 2/2
COPY dwrap_wrap.c .
RUN touch dwrap_wrap.c
RUN . /opt/esp/idf/export.sh && make BOARD=ESP32_GENERIC BOARD_VARIANT=""

# never cache build since this line
#ADD "https://www.random.org/cgi-bin/randbyte?nbytes=64&format=h" skipcache

####################
# CUSTOM RUN/DEBUG #
####################

#RUN . /opt/esp/idf/export.sh && make size



FROM debian:stable-slim
WORKDIR /usr/local/app

RUN apt-get update && apt-get -y upgrade \
    && apt-get -y install curl python3-venv socat

RUN curl -fsSL https://raw.githubusercontent.com/espressif/esp-emulator/main/install.sh | sh -s -- --version 1.7.0

RUN python3 -m venv .venv
RUN . .venv/bin/activate && pip install mpremote

COPY --from=build-fw /usr/local/app/micropython/ports/esp32/build-ESP32_GENERIC/firmware.bin fw-micropython-esp32.bin
# https://github.com/espressif/esp-emulator/issues/97#issuecomment-7455511770
RUN head -c 4096 /dev/zero | tr '\0' '\377' | cat - fw-micropython-esp32.bin > tmp.bin && mv tmp.bin fw-micropython-esp32.bin
COPY --from=build-fw /usr/local/app/micropython/ports/esp32/build-ESP32_GENERIC/micropython.elf fw-micropython-esp32.elf
COPY --from=build-fw /opt/esp/tools/xtensa-esp-elf/esp-*/xtensa-esp-elf/bin/xtensa-esp-elf-addr2line /usr/local/bin

COPY decode_backtrace.py .
COPY deploy.py .

# never cache build since this line
ADD "https://www.random.org/cgi-bin/randbyte?nbytes=64&format=h" skipcache

RUN ~/.local/bin/esp-emu --chip esp32 --firmware fw-micropython-esp32.bin --uart-tcp 127.0.0.1:5555 --timeout 36300s \
        --inject-on '>>> ' --inject 'print("helloX")\n' --exit-on '__my_done__' & \
    socat -R /dev/stdout TCP-LISTEN:5556 TCP:127.0.0.1:5555 | (python3 decode_backtrace.py fw-micropython-esp32.elf; kill -- -$$) & \
    . .venv/bin/activate && sleep 2 && mpremote connect socket://127.0.0.1:5556 + exec 'print("helloY")' + run --no-follow deploy.py + sleep 36000
