int readConstArray(const array<int>@ values, uint index) {
    return values[index];
}

void setArrayValue(array<int>@ values, uint index, int value) {
    values[index] = value;
}

void testArrayArguments() {
    array<int> values = {14, 29, 17};
    setArrayValue(values, 1, 83);
    print(int64(readConstArray(values, 1)));
}

void testNestedPrimitiveArrays() {
    array<array<int>> grid(3);
    int sum = 0;
    for (uint row = 0; row < grid.length(); ++row) {
        grid[row].resize(4);
        for (uint col = 0; col < grid[row].length(); ++col) {
            grid[row][col] = int(row * 10 + col);
            sum += grid[row][col];
        }
    }
    print(int64(sum));
}

void testArrayResize() {
    array<int> values(1, 6);
    int sum = 0;
    for (uint i = 1; i <= 4; ++i) {
        sum += values[i - 1];
        values.resize(64 * i);
        values[i] = int(i * 10);
        sum += values[i];
    }
    print(int64(sum));
}

void testArrayReadOutOfRange() {
    array<int> values(2, 3);
    print(int64(readConstArray(values, 0xffffffff)));
}

void testArrayWriteOutOfRange() {
    array<int> values(2, 3);
    setArrayValue(values, 2, 42);
}

void testNullArray() {
    array<int>@ values = null;
    print(int64(readConstArray(values, 0)));
}
