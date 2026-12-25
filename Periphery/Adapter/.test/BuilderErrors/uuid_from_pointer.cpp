// expect: conversion from 'const char*' to non-scalar type
#include <Adapter/BleAdapter.h>


const char *text = "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E";
BleAdapter::Uuid uuid = text;
