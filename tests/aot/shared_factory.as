// SPDX-License-Identifier: BSD-2-Clause

external shared class Item;

void main()
{
    Item@ item = Item();
    print(int64(item.value));
}
