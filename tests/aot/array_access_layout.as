void arrayAccessProbe() {
    array<int> values = {4, 19, 27};
    values[1] += values[2];
    print(int64(values[1]));
}

void independentProbe() {
    print(int64(73));
}
