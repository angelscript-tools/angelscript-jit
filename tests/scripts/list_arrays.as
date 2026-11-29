// SPDX-License-Identifier: BSD-2-Clause

void arrays()
{
    int[] numbers = {3, -2, 9};
    string[] words = {"first", "second"};
    for (uint i = 0; i < numbers.length(); ++i)
        print(numbers[i]);
    for (uint i = 0; i < words.length(); ++i)
        print(words[i]);
}

void nested_arrays()
{
    array<array<int>> rows = {{}, {4, 8}, {15}};
    print(rows.length());
    print(rows[0].length());
    print(rows[1][0]);
    print(rows[1][1]);
    print(rows[2][0]);
}
