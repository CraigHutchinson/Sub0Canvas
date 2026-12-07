double resize(double x, double k)
{
    return x * k;
}

double width(double w)
{
    return resize(w, 2);
}

double height(double h)
{
    return resize(h, 3);
}

double depth(double d)
{
    return scale(d, 4);
}
