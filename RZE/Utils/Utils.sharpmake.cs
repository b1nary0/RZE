using Sharpmake;

[Generate]
public class Utils : BaseProject
{
    public Utils()
        : base()
    {
        Name = "Utils";
        SourceRootPath = "Src";
    }

    public override void ConfigureAll(Project.Configuration conf, CommonTarget target)
    {
        base.ConfigureAll(conf, target);
        conf.Output = Configuration.OutputType.Lib;

        UsePrecompiledHeader(conf, target, "UtilsPCH");

        if (target.Platform == Platform.win64)
        {
            // DwmGetWindowAttribute (Platform/Windows/ShellWindows.cpp)
            conf.LibraryFiles.Add("dwmapi");
        }
    }
}