// SPDX-License-Identifier: BSD-2-Clause

void printFloatUnsigned32(float value)
{
    print(uint64(uint8(value)));
    print(uint64(uint16(value)));
    print(uint64(uint(value)));
}

void printDoubleUnsigned32(double value)
{
    print(uint64(uint8(value)));
    print(uint64(uint16(value)));
    print(uint64(uint(value)));
}

void printFloatCasts32(float value)
{
    print(int64(int8(value)));
    print(int64(int16(value)));
    print(int64(int(value)));
    printFloatUnsigned32(value);
}

void printDoubleCasts32(double value)
{
    print(int64(int8(value)));
    print(int64(int16(value)));
    print(int64(int(value)));
    printDoubleUnsigned32(value);
}

void printFloatCasts64(float value, bool fitsSigned)
{
    if (fitsSigned) print(int64(value));
    print(uint64(value));
}

void printDoubleCasts64(double value, bool fitsSigned)
{
    if (fitsSigned) print(int64(value));
    print(uint64(value));
}

void main()
{
    printFloatCasts32(-2.75f);
    printFloatCasts32(-0.75f);
    printFloatCasts32(-0.0f);
    printFloatCasts32(0.0f);
    printFloatCasts32(2.75f);
    printFloatCasts32(-32768.75f);
    printFloatCasts32(-128.75f);
    printFloatCasts32(127.75f);
    printFloatCasts32(255.75f);
    printFloatCasts32(32767.75f);
    printFloatCasts32(65535.75f);
    printFloatCasts32(-2147483648.0f);
    printFloatCasts32(2147483520.0f);
    printFloatUnsigned32(2147483904.0f);
    printFloatUnsigned32(4294967040.0f);

    printDoubleCasts32(-2.75);
    printDoubleCasts32(-0.75);
    printDoubleCasts32(-0.0);
    printDoubleCasts32(0.0);
    printDoubleCasts32(2.75);
    printDoubleCasts32(-32768.75);
    printDoubleCasts32(-128.75);
    printDoubleCasts32(127.75);
    printDoubleCasts32(255.75);
    printDoubleCasts32(32767.75);
    printDoubleCasts32(65535.75);
    // Truncation keeps these fractions within the signed 32-bit range.
    printDoubleCasts32(-2147483648.75);
    printDoubleCasts32(2147483647.75);
    printDoubleUnsigned32(2147483649.75);
    printDoubleUnsigned32(4294967295.75);

    // The factors are exactly representable powers of two.
    const double doubleSplit = 2147483648.0 * 4294967296.0;
    const float floatSplit = float(doubleSplit);
    const float floatStep = 549755813888.0f; // 2^39, the spacing immediately below 2^63.

    printFloatCasts64(-2.75f, true);
    printFloatCasts64(0.0f, true);
    printFloatCasts64(2.75f, true);
    printFloatCasts64(-floatSplit, true);
    printFloatCasts64(floatSplit - floatStep, true);
    printFloatCasts64(floatSplit, false);
    printFloatCasts64(2.0f * floatSplit - 2.0f * floatStep, false);

    printDoubleCasts64(-2.75, true);
    printDoubleCasts64(0.0, true);
    printDoubleCasts64(2.75, true);
    printDoubleCasts64(-doubleSplit, true);
    printDoubleCasts64(doubleSplit - 1024.0, true);
    printDoubleCasts64(doubleSplit, false);
    printDoubleCasts64(2.0 * doubleSplit - 2048.0, false);
}
