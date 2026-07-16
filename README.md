# STM32MP1 Yocto examples

## Table of Contents

- [STM32MP1 Yocto examples](#stm32mp1-yocto-examples)
  - [Table of Contents](#table-of-contents)
  - [About](#about)
  - [Project structure](#project-structure)
  - [Samples](#samples)


## About 

This repo contains samples to use yocto and generate images for [STM32MP157F-DK2](https://www.st.com/en/evaluation-tools/stm32mp157f-dk2.html). All the demos were compiled under Ubuntu 24.04

## Project structure

## Samples

- Hello world sample: it runs a small program written in C that displays "hello, world!" on the console. In order to see this, you need to connect your PC to USB (STLink) and connect using minicom. Build it with `bitbake hello_world`. The documentation under [hello_world](docs/hello_world.md) explains how the image was generated and how to flash the demo.
- Graphics demo sample: a touchscreen vending machine UI written in C (raw DRM/KMS output + raw evdev touch input, no X11/Wayland/Qt) that runs full-screen on the DSI panel, started automatically at boot. Build it with `bitbake graphics_demo`. The documentation under [graphics_demo](docs/graphics_demo.md) explains how the image was generated and how to flash the demo.

Each sample is its own buildable image (`hello_world`, `graphics_demo`) — a thin wrapper around `core-image-base` that just adds that sample's app — so you can build one without the other. Bare `core-image-base` still builds too, with neither app installed.

