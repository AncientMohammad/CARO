simple CAROSim
{
    parameters:
        string mode = default("caro");
        double simDuration @unit(s) = default(80s);
        double controlInterval @unit(s) = default(1s);
        string outputFile = default("results/metrics.csv");
}

network CARONetwork
{
    submodules:
        caro: CAROSim {
            @display("i=block/cogwheel");
        }
}
