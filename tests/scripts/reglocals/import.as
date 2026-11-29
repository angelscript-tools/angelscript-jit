// SPDX-License-Identifier: BSD-2-Clause

import int addValues(int lhs, double rhs) from "reglocals_provider";

void main()
{
    int left = 4, right = 7;
    double low = 1.5, high = 2.5;
    left += right;
    right -= 2;
    low += high;
    high *= 2;

    left += addValues(left, low);

    right += left;
    high += low;
    print(int64(left));
    print(int64(right));
    print(int64(low * 2));
    print(int64(high * 2));
}
