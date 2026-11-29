// SPDX-License-Identifier: BSD-2-Clause

void main()
{
    AotHandle@ handle = getAotHandle();
    if (handle !is null)
        print(uint64(37));
}
