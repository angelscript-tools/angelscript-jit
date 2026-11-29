// SPDX-License-Identifier: BSD-2-Clause

uint excludedCallee(uint value)
{
    value = value * value + 1;
    value = value * value + 2;
    value = value * value + 3;
    value = value * value + 4;
    value = value * value + 5;
    value = value * value + 6;
    value = value * value + 7;
    value = value * value + 8;
    value = value * value + 9;
    value = value * value + 10;
    value = value * value + 11;
    value = value * value + 12;
    return value;
}

void main()
{
    print(uint64(excludedCallee(3)));
}
