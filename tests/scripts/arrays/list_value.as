// SPDX-License-Identifier: BSD-2-Clause

enum ListItem
{
    Item = 37
};

void main()
{
    ListValue instance = {ListItem::Item};
    print(instance.value);
}
