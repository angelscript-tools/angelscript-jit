void testPrimitiveArrays() {
    array<bool> flags(2);
    flags[1] = true;
    print(int64(flags[1] && !flags[0] ? 1 : 0));

    array<int8> signedBytes(2);
    signedBytes[1] = int8(-103);
    print(int64(signedBytes[1]));

    array<uint8> bytes(2);
    bytes[1] = uint8(223);
    print(uint64(bytes[1]));

    array<int16> signedWords(2);
    signedWords[1] = int16(-30003);
    print(int64(signedWords[1]));

    array<uint16> words(2);
    words[1] = uint16(60003);
    print(uint64(words[1]));

    array<int> signedDwords(2);
    signedDwords[1] = -2000000003;
    print(int64(signedDwords[1]));

    array<uint> dwords(2);
    dwords[1] = 4000000003;
    print(uint64(dwords[1]));

    array<int64> signedQwords(2);
    signedQwords[1] = -int64(5000000003);
    print(signedQwords[1]);

    array<uint64> qwords(2);
    qwords[1] = uint64(17000000000);
    print(qwords[1]);

    array<float> floats(2);
    floats[1] = -2.75f;
    print(int64(floats[1] * 4.0f));

    array<double> doubles(2);
    doubles[1] = double(41) / 8.0;
    print(int64(doubles[1] * 8.0));
}
