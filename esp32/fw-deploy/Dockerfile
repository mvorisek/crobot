FROM debian:stable-slim
WORKDIR /usr/local/app

RUN apt-get update && apt-get -y upgrade \
    && apt-get -y install curl python3-venv socat

RUN curl -fsSL https://raw.githubusercontent.com/espressif/esp-emulator/main/install.sh | sh -s -- --version 1.4.0

RUN python3 -m venv .venv
RUN . .venv/bin/activate && pip install mpremote

RUN curl -fsSL -o fw-micropython-esp32.bin https://micropython.org/resources/firmware/ESP32_GENERIC-20260824-v1.29.0.bin \
    # https://github.com/espressif/esp-emulator/issues/97#issuecomment-7455511770
    && head -c 4096 /dev/zero | tr '\0' '\377' | cat - fw-micropython-esp32.bin > tmp.bin && mv tmp.bin fw-micropython-esp32.bin

# never cache build since this line
ADD "https://www.random.org/cgi-bin/randbyte?nbytes=64&format=h" skipcache

COPY deploy.py .

RUN ~/.local/bin/esp-emu --chip esp32 --firmware fw-micropython-esp32.bin --uart-tcp 127.0.0.1:5555 --timeout 36300s \
        --inject-on '>>> ' --inject 'print("helloX")\n' --exit-on '__my_done__' & \
    socat -R /dev/stdout TCP-LISTEN:5556 TCP:127.0.0.1:5555 & \
    . .venv/bin/activate && sleep 2 && mpremote connect socket://127.0.0.1:5556 + exec 'print("helloY")' + run --no-follow deploy.py + sleep 36000
