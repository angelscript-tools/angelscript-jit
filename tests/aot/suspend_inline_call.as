// SPDX-License-Identifier: BSD-2-Clause

int leaf(int value)
{
    return value + 1;
}

int caller()
{
    return leaf(41);
}
