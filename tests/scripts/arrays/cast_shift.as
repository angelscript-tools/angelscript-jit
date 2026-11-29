// SPDX-License-Identifier: BSD-2-Clause

interface CastSource {}

interface CastTarget
{
    int value();
}

class CastObject : CastSource, CastTarget
{
    int value() { return 37; }
}

int castProbe(CastSource@ source)
{
    CastTarget@ target = cast<CastTarget>(source);
    return target is null ? -1 : target.value();
}

void main()
{
    CastObject object;
    print(int64(castProbe(object)));
}
