#include "matlabneeds.hpp"

#include <algorithm>
#include <unordered_map>

#include "strutil.hpp"

namespace blit {

namespace {

struct Group {
    std::string_view product, package, names;
};

// Each product's functions, by where Octave has them (looked up in Octave
// 11.3 with its packages known). MATLAB's own that Octave has are not here:
// they need nothing.
constexpr Group kFunctions[] = {
    {"MATLAB", "datatypes",
     "string convertStringsToChars convertCharsToStrings datetime duration calendarDuration NaT days hours minutes seconds milliseconds years caldays "
     "calmonths calyears isdatetime isduration table array2table cell2table struct2table istable categorical iscategorical missing"},
    {"MATLAB", "",
     "strings strlength contains splitlines join eraseBetween extractBetween extractAfter extractBefore extract replace replaceBetween insertAfter "
     "insertBefore pad strip count matches compose convertContainedStringsToChars reverse lettersPattern digitsPattern pattern wildcardPattern "
     "alphanumericsPattern whitespacePattern isStringScalar splitapply between dateshift timeofday posixtime juliandate exceltime second tzoffset isbetween "
     "table2array table2cell table2struct readtable writetable timetable readtimetable writetimetable array2timetable table2timetable timetable2table "
     "istimetable head tail addvars removevars renamevars movevars mergevars splitvars groupsummary grouptransform groupcounts varfun rowfun innerjoin "
     "outerjoin findgroups stack unstack rows2vars summary retime synchronize timerange withtol readmatrix writematrix readcell writecell readlines "
     "writelines readvars detectImportOptions spreadsheetImportOptions delimitedTextImportOptions readstruct writestruct readdictionary categories addcats "
     "removecats renamecats reordercats mergecats countcats discretize histcounts histcounts2 dictionary isdictionary configureDictionary tiledlayout "
     "nexttile sgtitle exportgraphics exportapp copygraphics yyaxis yregion xregion histogram histogram2 heatmap boxchart swarmchart bubblechart "
     "bubblechart3 geoplot geobasemap geoscatter geoaxes geobubble stackedplot scatterhistogram parallelplot wordcloud polarplot polaraxes polarscatter "
     "polarhistogram rlim fplot3 fsurf fcontour fimplicit fimplicit3 fmesh animatedline addpoints clearpoints getpoints donutchart piechart xtickformat "
     "ytickformat colororder linestyleorder theme fontsize fontname subtitle sky abyss nebula streamslice alphaShape datacursormode datatip brush parula "
     "cameratoolbar VideoWriter VideoReader uiaxes uibutton uigridlayout uilabel uieditfield uidropdown uislider uispinner uicheckbox uilistbox uitextarea "
     "uigauge uiknob uilamp uiswitch uitree uialert uiconfirm uiprogressdlg uihtml uistyle appdesigner guide uitab uitabgroup timer timerfind timerfindall "
     "start stop websave tcpclient tcpserver udpport serialport serialportlist visadev bluetooth ble matfile fileDatastore tabularTextDatastore "
     "imageDatastore datastore tall gather mapreduce parquetread parquetwrite parquetinfo h5read h5write h5info h5create h5disp ncread ncwrite ncinfo "
     "nccreate sqlite memmapfile mustBeText mustBeTextScalar mustBeFile mustBeFolder mustBeA mustBeVector mustBeInRange mustBeScalarOrEmpty getReport "
     "MException isenum matlabshared testsuite runtests functiontests testrunner runperf buildplan buildtool codeIssues checkcode mlint timeit gputimeit "
     "bench isMATLABReleaseOlderThan matlabRelease userpath pathtool matlabshell pyenv pyrun pyrunfile py libpointer loadlibrary calllib unloadlibrary coder "
     "docsearch winopen ode113 ode23t ode23tb ode78 ode89 ode odextend deval bvp4c bvp5c bvpinit pdepe dde23 ddesd ddeset griddedInterpolant "
     "scatteredInterpolant nufft smoothdata filloutliers rmoutliers maxk mink topkrows islocalmax islocalmin ischange trenddecomp pagemtimes pageinv pagesvd "
     "pagenorm pagemldivide pageeig decomposition lsqminnorm ldl svdsketch expmv graph digraph shortestpath conncomp bfsearch dfsearch minspantree maxflow "
     "centrality distances adjacency incidence toposort delaunayTriangulation triangulation boundary polyshape polybuffer RandStream equilibrate dissect "
     "allunique numunique clip isapprox validatePath xlsread xlswrite cdfread fitsread combinations backgroundPool parfeval afterEach fetchOutputs"},
    {"MATLAB", "financial",
     "year month day hour minute"},
    {"MATLAB", "statistics",
     "makima fillmissing rmmissing ismissing standardizeMissing isoutlier"},
    {"MATLAB", "dicom",
     "dicomread"},
    {"MATLAB", "image",
     "imresize imapprox"},
    {"Signal Processing Toolbox", "signal",
     "butter cheby1 cheby2 ellip besself buttord cheb1ord cheb2ord ellipord freqs grpdelay phasez phasedelay impz impzlength stepz zplane fir1 fir2 firls "
     "firpm firpmord fircls kaiserord sgolay sgolayfilt filtfilt medfilt1 pwelch cpsd mscohere tfestimate spectrogram pmtm pburg pyulear pcov pmusic "
     "rootmusic peig xcorr xcov xcorr2 findpeaks hilbert decimate interp resample downsample upfirdn buffer hann kaiser chebwin tukeywin gausswin flattopwin "
     "blackmanharris triang rectwin window parzenwin nuttallwin taylorwin barthannwin bohmanwin enbw chirp sawtooth square pulstran rectpuls tripuls "
     "gauspuls gmonopuls diric vco tf2sos sos2tf zp2sos sos2zp sos2ss ss2sos tf2zpk tf2zp zp2tf tf2ss ss2tf zp2ss ss2zp tf2latc latc2tf sosfilt latcfilt "
     "bilinear impinvar lp2bp lp2bs lp2hp lp2lp residuez polystab polyscale lpc levinson rlevinson arburg aryule arcov armcov prony stmcb invfreqz invfreqs "
     "czt dct idct goertzel rceps cceps icceps snr sinad thd sfdr toi bandpower risetime falltime settlingtime overshoot dutycycle pulsewidth midcross "
     "statelevels zerophase filtord firtype isminphase isallpass islinphase filt2block sptool wvtool wintool fvtool db db2pow pow2db seqperiod strips "
     "udecode uencode"},
    {"Signal Processing Toolbox", "core",
     "freqz periodogram stft hamming hanning blackman bartlett sinc"},
    {"Signal Processing Toolbox", "",
     "designfilt digitalFilter lowpass highpass bandpass bandstop hampel pspectrum istft findsignal findchangepts envelope obw powerbw meanfreq medfreq "
     "isfir instfreq dtw edr eqtflength signalAnalyzer filterDesigner fsst wvd xspectrogram cusum specgram"},
    {"Signal Processing Toolbox", "control",
     "upsample isstable db2mag mag2db"},
    {"Signal Processing Toolbox", "communications",
     "dftmtx alignsignals finddelay marcumq"},
    {"Control System Toolbox", "control",
     "tf ss zpk frd pid pidstd pidtune step impulse initial lsim bode bodemag bodeplot nyquist nichols margin allmargin rlocus rlocusplot sisotool pole zero "
     "pzmap iopzmap damp dcgain evalfr freqresp sigma place lqr dlqr lqi lqrd lqg kalman kalmd care dare lyap dlyap lyapchol gram ctrb obsv ctrbf obsvf "
     "feedback series parallel append connect sumblk minreal sminreal balreal balred modred hsvd c2d d2c d2d ssdata tfdata zpkdata dssdata ss2ss canon reg "
     "estim stepinfo lsiminfo stepplot impulseplot pade thiran augstate isproper issiso isct isdt filt rss drss covar ltiview realp genss lft"},
    {"Control System Toolbox", "",
     "pid2 pidTuner controlSystemDesigner acker icare idare ssbal drmodel rmodel augw linearSystemAnalyzer looptune systune ltiblock tunableGain"},
    {"Control System Toolbox", "core",
     "bandwidth norm"},
    {"Image Processing Toolbox", "image",
     "imfilter fspecial imadjust histeq adapthisteq imhist graythresh im2bw im2uint8 im2uint16 mat2gray imcrop imrotate imwarp imtransform maketform "
     "affine2d projective2d imref2d fitgeotrans imregister imregtform cpselect cp2tform normxcorr2 edge hough houghpeaks houghlines imfindcircles viscircles "
     "bwlabel bwlabeln bwconncomp regionprops labelmatrix label2rgb bwareaopen bwboundaries bwtraceboundary bwperim bwmorph bwdist bwselect bwarea bweuler "
     "bwhitmiss bwpack bwulterode imfill imclearborder imdilate imerode imopen imclose imtophat imbothat strel imreconstruct imregionalmax imregionalmin "
     "imextendedmax imextendedmin imhmax imhmin imimposemin watershed activecontour multithresh imquantize medfilt2 wiener2 ordfilt2 stdfilt rangefilt "
     "entropyfilt entropy colfilt nlfilter blockproc im2col col2im imnoise deconvwnr deconvlucy deconvreg deconvblind edgetaper psf2otf otf2psf corr2 mean2 "
     "std2 imadd imsubtract immultiply imdivide imabsdiff imcomplement imlincomb imfuse imshowpair montage implay imtool improfile impixel impixelinfo "
     "imcontour imroi roipoly poly2mask rgb2ycbcr ycbcr2rgb makecform applycform graycomatrix graycoprops radon iradon fanbeam ifanbeam phantom qtdecomp "
     "dct2 idct2 dctmtx padarray checkerboard subimage imsharpen nitfread intlut iptsetpref iptgetpref"},
    {"Image Processing Toolbox", "",
     "imgaussfilt imbinarize im2gray bwareafilt bwskel offsetstrel superpixels grabcut grayconnected immse psnr ssim drawrectangle drawpolygon drawcircle "
     "createMask rgb2lab lab2rgb rgb2ntsc ntsc2rgb rgb2xyz xyz2rgb imoverlay imsegkmeans locallapfilt imguidedfilter imbilatfilt imnlmfilt imtranslate "
     "imresize3 imreducehaze"},
    {"Image Processing Toolbox", "core",
     "im2double"},
    {"Image Processing Toolbox", "dicom",
     "dicominfo dicomwrite"},
    {"Statistics and Machine Learning Toolbox", "statistics",
     "normpdf normcdf norminv normrnd normfit normstat normlike tpdf tcdf tinv trnd chi2pdf chi2cdf chi2inv chi2rnd fpdf fcdf finv frnd betapdf betacdf "
     "betainv betarnd binopdf binocdf binoinv binornd poisspdf poisscdf poissinv poissrnd exppdf expcdf expinv exprnd gampdf gamcdf gaminv gamrnd lognpdf "
     "logncdf logninv lognrnd unifpdf unifcdf unifinv unifrnd unidpdf unidrnd wblpdf wblcdf wblinv wblrnd geopdf geornd hygepdf nbinpdf raylpdf raylrnd "
     "evpdf gevpdf gppdf mvnpdf mvncdf mvnrnd mvtrnd random pdf cdf icdf makedist fitdist mle ttest ttest2 ztest vartest vartest2 signrank ranksum signtest "
     "kstest kstest2 adtest chi2gof runstest fishertest friedman kruskalwallis anova1 anova2 anovan manova1 multcompare regress ridge stepwisefit fitlm "
     "glmfit glmval mnrfit pca pcacov pcares princomp factoran cmdscale canoncorr procrustes kmeans linkage cluster clusterdata dendrogram cophenet "
     "inconsistent pdist pdist2 squareform silhouette evalclusters fitgmdist knnsearch rangesearch createns KDTreeSearcher fitcsvm fitcdiscr fitcnet "
     "crossval cvpartition confusionmat confusionchart hmmviterbi hmmgenerate jackknife datasample fullfact ff2n nanmean nansum nanmax nanmin tabulate "
     "grpstats crosstab grp2idx boxplot normplot qqplot histfit gscatter ecdf cdfplot tiedrank trimmean geomean harmmean copulapdf copularnd x2fx"},
    {"Statistics and Machine Learning Toolbox", "",
     "lillietest jbtest robustfit lasso stepwiselm fitglm fitnlm fitlme fitrm nlinfit nlparci nlpredci polyconf regstats mnrval rotatefactors nnmf mdscale "
     "tsne kmedoids gmdistribution dbscan spectralcluster fitcknn fitctree fitcnb fitcensemble fitcecoc fitrsvm fitrtree fitrgp fitrlinear fitrensemble "
     "fitrnet TreeBagger predict perfcurve classify hmmtrain hmmdecode bootstrp bootci randsample lhsdesign sobolset haltonset nanstd nanmedian nanvar "
     "probplot gplotmatrix ksdensity partialcorr dummyvar ordinal nominal bayesopt hyperparameters sequentialfs relieff"},
    {"Statistics and Machine Learning Toolbox", "core",
     "zscore corr moment"},
    {"Optimization Toolbox", "optim",
     "fmincon lsqnonlin lsqcurvefit lsqlin quadprog fminimax fgoalattain fseminf optimoptions optimtool"},
    {"Optimization Toolbox", "core",
     "fminunc fsolve"},
    {"Optimization Toolbox", "",
     "linprog intlinprog coneprog secondordercone optimproblem optimvar optimexpr optimconstr eqnproblem mpsread"},
    {"Optimization Toolbox", "symbolic",
     "solve"},
    {"Global Optimization Toolbox", "",
     "ga gamultiobj particleswarm patternsearch simulannealbnd surrogateopt paretosearch MultiStart GlobalSearch gaoptimset saoptimset"},
    {"Symbolic Math Toolbox", "symbolic",
     "sym syms symfun vpa simplify expand dsolve vpasolve pretty children heaviside dirac sympref"},
    {"Symbolic Math Toolbox", "",
     "subs collect factorize int limit taylor laplace ilaplace fourier ifourier ztrans iztrans assume assumptions matlabFunction jacobian hessian latex "
     "symsum symprod isolate rewrite numden partfrac"},
    {"Symbolic Math Toolbox", "core",
     "diff ezplot"},
    {"Curve Fitting Toolbox", "",
     "fit fittype fitoptions cfit cftool curveFitter smooth csaps csape csapi spaps spap2 spapi spmak ppmak fnplt fnval fnder fnint coeffvalues confint "
     "predint"},
    {"DSP System Toolbox", "",
     "dsp mfilt"},
    {"DSP System Toolbox", "signal",
     "fdesign design"},
    {"Communications Toolbox", "communications",
     "awgn qammod qamdemod pskmod pskdemod fskmod fskdemod dpskmod dpskdemod pammod pamdemod ammod amdemod fmmod fmdemod pmmod pmdemod rcosdesign biterr "
     "symerr berawgn bertool qfunc qfuncinv convenc vitdec poly2trellis rsenc rsdec bchenc bchdec encode decode gf gfadd gfconv gfprimfd randerr randsrc wgn "
     "scatterplot eyediagram de2bi bi2de huffmandict huffmanenco huffmandeco arithenco arithdeco quantiz lloyds dpcmenco intrlv deintrlv randintrlv "
     "matintrlv oqpskmod genqammod modnorm"},
    {"Communications Toolbox", "",
     "crcgenerator comm bi2int int2bi ofdmmod ofdmdemod mskmod"},
    {"Deep Learning Toolbox", "",
     "trainNetwork trainnet trainingOptions dlarray dlgradient dlfeval dlnetwork layerGraph convolution2dLayer fullyConnectedLayer softmaxLayer reluLayer "
     "classificationLayer regressionLayer lstmLayer imageInputLayer sequenceInputLayer maxPooling2dLayer batchNormalizationLayer dropoutLayer feedforwardnet "
     "patternnet fitnet train newff sim alexnet googlenet resnet18 resnet50 minibatchqueue adamupdate mapminmax premnmx"},
    {"Parallel Computing Toolbox", "",
     "parpool gcp parcluster batch gpuArray gpuDevice gpuDeviceCount distributed codistributed spmdIndex numlabs labindex labSend labReceive createJob "
     "createTask submit parfevalOnAll pagefun mapreducer ticBytes tocBytes"},
    {"Fuzzy Logic Toolbox", "",
     "mamfis sugfis newfis addvar addmf addrule evalfis readfis writefis plotmf plotfis gensurf trimf trapmf gaussmf gbellmf sigmf anfis genfis fcm fuzzy "
     "defuzz showrule ruleview surfview"},
    {"Wavelet Toolbox", "",
     "cwt icwt dwt idwt wavedec waverec dwt2 idwt2 wavedec2 waverec2 wfilters wdenoise wden modwt imodwt appcoef detcoef wmaxlev waveinfo wavemenu "
     "wcoherence"},
    {"Mapping Toolbox", "",
     "geoshow mapshow shaperead shapewrite worldmap axesm deg2km km2deg distance azimuth referenceSphere wgs84Ellipsoid geodetic2ecef ecef2geodetic "
     "geodetic2enu readgeoraster geotiffread"},
    {"Computer Vision Toolbox", "",
     "detectSURFFeatures detectHarrisFeatures detectORBFeatures extractFeatures matchFeatures estimateCameraParameters estimateFundamentalMatrix insertShape "
     "insertText insertObjectAnnotation pointCloud pcread pcshow vision ocr trainYOLOv4ObjectDetector"},
    {"Fixed-Point Designer", "",
     "fi fimath numerictype fipref fxpopt"},
    {"Simulink", "",
     "simset simget open_system load_system save_system close_system new_system add_block add_line set_param get_param find_system bdroot gcb gcs slbuild "
     "Simulink"},
    {"Simscape", "",
     "simscape ssc_new"},
    {"System Identification Toolbox", "",
     "iddata tfest ssest arx armax oe bj n4sid procest pem idtf idss idpoly compare idfrd nlarx nlhw impulseest advice idinput getexp resid"},
    {"Robotics System Toolbox", "",
     "rigidBodyTree inverseKinematics importrobot eul2quat quat2eul eul2rotm rotm2eul quat2rotm rotm2quat axang2rotm trvec2tform tform2trvec"},
    {"Data Acquisition Toolbox", "",
     "daq daqlist addinput addoutput analoginput"},
    {"Instrument Control Toolbox", "",
     "gpib visa tcpip udp serial instrfind instrreset i2c spi"},
    {"Financial Toolbox", "financial",
     "blsprice blsimpv blsdelta fints portopt frontcon irr payper pvfix tick2ret ret2tick sharpe maxdrawdown candle Portfolio"},
    {"Financial Toolbox", "",
     "npv"},
    {"Database Toolbox", "",
     "database sqlread sqlwrite databaseImportOptions"},
    {"Database Toolbox", "core",
     "exec"},
    {"Database Toolbox", "financial",
     "fetch"},
    {"Text Analytics Toolbox", "",
     "tokenizedDocument bagOfWords fitlda wordEmbedding"},
    {"Audio Toolbox", "",
     "audioDeviceReader audioDeviceWriter mfcc melSpectrogram pitch integratedLoudness audioFeatureExtractor"},
    {"MATLAB Coder", "",
     "codegen"},
    {"Aerospace Toolbox", "",
     "atmosisa atmoscoesa dcm2quat quatmultiply quatrotate angle2dcm dcm2angle lla2ecef ecef2lla"},
    {"Partial Differential Equation Toolbox", "",
     "createpde generateMesh solvepde pdeplot initmesh pdetool assempde multicuboid importGeometry"},
    {"Phased Array System Toolbox", "",
     "phased physconst arrayfactor"},
    {"Robust Control Toolbox", "",
     "hinfsyn h2syn musyn mixsyn ureal uss mussv robstab wcgain ncfsyn"},
    {"Model Predictive Control Toolbox", "",
     "mpc mpcmove mpcstate"},
    {"Econometrics Toolbox", "",
     "arima garch egarch estimate forecast infer adftest kpsstest autocorr parcorr archtest vecm varm"},
};

struct Pair {
    std::string_view name, says;
};

constexpr Pair kInstead[] = {
    {"addvars", "add a field to a struct of columns"},
    {"allunique", "numel(unique(x)) == numel(x)"},
    {"animatedline", "keep the line's handle and set(h, 'xdata', x, 'ydata', y)"},
    {"array2table", "a struct of columns, or the matrix itself"},
    {"boxchart", "boxplot (the statistics package)"},
    {"categorical", "[names, ~, index] = unique(c), and the index"},
    {"clip", "min(max(x, lo), hi)"},
    {"contains", "~isempty(strfind(text, part)), or for a cell of texts ~cellfun(@isempty, strfind(c, part))"},
    {"count", "numel(strfind(text, part))"},
    {"datetime", "datenum, now, clock and datestr"},
    {"days", "a number of days (datenum's unit)"},
    {"detectImportOptions", "textscan's or importdata's own arguments"},
    {"dictionary", "containers.Map"},
    {"discretize", "lookup(edges, x)"},
    {"duration", "a number of seconds or days"},
    {"exportgraphics", "print(f, 'name.png', '-dpng', '-r150')"},
    {"extractAfter", "regexp with a token, or strfind and an index"},
    {"extractBefore", "strtok, or strfind and an index"},
    {"extractBetween", "regexp(text, 'a(.*?)b', 'tokens')"},
    {"fillmissing", "interp1 over the values that are there"},
    {"fimplicit", "ezplot, or contour(x, y, f, [0 0])"},
    {"findgroups", "[names, ~, group] = unique(x)"},
    {"fmincon", "sqp, or fmincon of the optim package"},
    {"functiontests", "Octave's own tests: %!test blocks and the test function"},
    {"getReport", "err.message, and err.stack for where"},
    {"griddedInterpolant", "interp1, interp2 or interpn"},
    {"groupsummary", "accumarray(group, values, [], @mean)"},
    {"h5read", "load('-hdf5', file)"},
    {"heatmap", "imagesc and colorbar"},
    {"histcounts", "histc(x, edges)"},
    {"histogram", "hist"},
    {"isStringScalar", "ischar(x) && isrow(x)"},
    {"isoutlier", "abs(x - median(x)) > 3 * 1.4826 * mad(x, 1)"},
    {"join", "strjoin"},
    {"linprog", "glpk"},
    {"lsqcurvefit", "lsqnonlin of the optim package, or fminsearch"},
    {"matfile", "load(file, 'name')"},
    {"maxk", "sort(x, 'descend')(1:k)"},
    {"MException", "error(id, format, ...), and in a catch the err it gives"},
    {"mink", "sort(x)(1:k)"},
    {"missing", "NaN, or an empty text"},
    {"nexttile", "subplot(rows, columns, k)"},
    {"ode113", "ode45"},
    {"pad", "sprintf('%-20s', text)"},
    {"pagemtimes", "a loop over the pages"},
    {"parfeval", "parcellfun of the parallel package, or a loop"},
    {"parpool", "nothing: parfor runs one after another"},
    {"polarplot", "polar"},
    {"posixtime", "time()"},
    {"quadprog", "qp"},
    {"readcell", "textscan, or csv2cell of the io package"},
    {"readlines", "strsplit(fileread(file), \"\\n\")"},
    {"readmatrix", "dlmread or csvread"},
    {"readtable", "textscan or importdata, columns into a struct"},
    {"replace", "strrep"},
    {"runtests", "test NAME, for %!test blocks"},
    {"scatteredInterpolant", "griddata"},
    {"sgtitle", "annotation, or the first axes' title"},
    {"smoothdata", "movmean or movmedian"},
    {"splitapply", "accumarray, or cellfun over the groups"},
    {"splitlines", "strsplit(text, \"\\n\")"},
    {"stop", "nothing: Octave has no timers"},
    {"string", "char, num2str or a cell of texts"},
    {"strings", "repmat({''}, m, n)"},
    {"strip", "strtrim"},
    {"strlength", "numel, or cellfun(@numel, c)"},
    {"struct2table", "the struct itself"},
    {"subtitle", "title({'first line', 'second line'})"},
    {"table", "a struct of columns"},
    {"tiledlayout", "subplot"},
    {"timeit", "tic and toc around it"},
    {"timer", "a loop with pause"},
    {"trainnet", "nothing in Octave does this"},
    {"uiaxes", "axes in a figure"},
    {"uibutton", "uicontrol('style', 'pushbutton')"},
    {"vpa", "vpa of the symbolic package"},
    {"websave", "urlwrite"},
    {"writematrix", "dlmwrite or csvwrite"},
    {"writetable", "fprintf a line at a time, or cell2csv of the io package"},
    {"xlsread", "xlsread of the io package"},
    {"xlswrite", "xlswrite of the io package"},
    {"yyaxis", "plotyy"},
};

constexpr Pair kFeatures[] = {
    {"MATLAB", "MATLAB"},
    {"Simulink", "SIMULINK"},
    {"Aerospace Toolbox", "Aerospace_Toolbox"},
    {"Audio Toolbox", "Audio_System_Toolbox"},
    {"Communications Toolbox", "Communication_Toolbox"},
    {"Computer Vision Toolbox", "Video_and_Image_Blockset"},
    {"Control System Toolbox", "Control_Toolbox"},
    {"Curve Fitting Toolbox", "Curve_Fitting_Toolbox"},
    {"DSP System Toolbox", "Signal_Blocks"},
    {"Data Acquisition Toolbox", "Data_Acq_Toolbox"},
    {"Database Toolbox", "Database_Toolbox"},
    {"Deep Learning Toolbox", "Neural_Network_Toolbox"},
    {"Econometrics Toolbox", "Econometrics_Toolbox"},
    {"Embedded Coder", "RTW_Embedded_Coder"},
    {"Financial Toolbox", "Financial_Toolbox"},
    {"Fixed-Point Designer", "Fixed_Point_Toolbox"},
    {"Fuzzy Logic Toolbox", "Fuzzy_Toolbox"},
    {"Global Optimization Toolbox", "GADS_Toolbox"},
    {"Image Processing Toolbox", "Image_Toolbox"},
    {"Instrument Control Toolbox", "Instr_Control_Toolbox"},
    {"MATLAB Coder", "MATLAB_Coder"},
    {"MATLAB Compiler", "Compiler"},
    {"Mapping Toolbox", "MAP_Toolbox"},
    {"Model Predictive Control Toolbox", "MPC_Toolbox"},
    {"Optimization Toolbox", "Optimization_Toolbox"},
    {"Parallel Computing Toolbox", "Distrib_Computing_Toolbox"},
    {"Partial Differential Equation Toolbox", "PDE_Toolbox"},
    {"Phased Array System Toolbox", "Phased_Array_System_Toolbox"},
    {"Robotics System Toolbox", "Robotics_System_Toolbox"},
    {"Robust Control Toolbox", "Robust_Toolbox"},
    {"Signal Processing Toolbox", "Signal_Toolbox"},
    {"Simscape", "Simscape"},
    {"Simulink Coder", "Real-Time_Workshop"},
    {"Stateflow", "Stateflow"},
    {"Statistics and Machine Learning Toolbox", "Statistics_Toolbox"},
    {"Symbolic Math Toolbox", "Symbolic_Toolbox"},
    {"System Identification Toolbox", "Identification_Toolbox"},
    {"Text Analytics Toolbox", "Text_Analytics_Toolbox"},
    {"Wavelet Toolbox", "Wavelet_Toolbox"},
};

const std::unordered_map<std::string_view, MatlabKnown>& table() {
    static const std::unordered_map<std::string_view, MatlabKnown> all = [] {
        std::unordered_map<std::string_view, MatlabKnown> m;
        for (const Group& g : kFunctions)
            for (size_t at = 0; at < g.names.size();) {
                const size_t sp = std::min(g.names.find(' ', at), g.names.size());
                m.emplace(g.names.substr(at, sp - at), MatlabKnown{g.product, g.package});
                at = sp + 1;
            }
        return m;
    }();
    return all;
}

template <size_t N>
std::string_view find(const Pair (&pairs)[N], std::string_view name) {
    for (const Pair& p : pairs)
        if (p.name == name) return p.says;
    return {};
}

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool word(char c) { return letter(c) || (c >= '0' && c <= '9') || c == '_'; }

constexpr std::string_view kKeywords[] = {"break", "case",  "catch",    "classdef", "continue",  "else",   "elseif", "end",    "endfunction", "endif", "for",
                                          "function", "global", "if", "otherwise", "parfor", "persistent", "return", "spmd", "switch", "try", "while"};
// (What gives a graphics handle: an object with properties in MATLAB, a number in Octave.)
constexpr std::string_view kHandles[] = {"axes", "bar", "colorbar", "contour", "errorbar", "figure", "gca", "gcf", "groot", "imagesc", "legend", "line", "loglog",
                                         "patch", "plot", "plot3", "scatter", "semilogx", "semilogy", "stairs", "stem", "subplot", "surf", "text", "title", "xlabel", "ylabel"};

template <size_t N>
bool among(const std::string_view (&all)[N], std::string_view w) {
    return std::ranges::find(all, w) != std::end(all);
}

struct Token {
    enum Kind : u8 { kName, kText, kChars, kNumber, kMark, kLine } kind = kMark;
    std::string_view s;   // (kText and kChars: with their quotes)
    u32 line = 1;
    bool spaced = false;  // white space before it
};

// The code as words: comments (block ones too), continuations left out, a '
// told from a transpose, "..." from '...'.
std::vector<Token> tokens(std::string_view text) {
    std::vector<Token> out;
    u32 line = 1;
    bool line_start = true, spaced = false;
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (c == '\n') {
            out.push_back({Token::kLine, text.substr(i, 1), line, spaced});
            ++line, ++i;
            line_start = true, spaced = false;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            spaced = true, ++i;
            continue;
        }
        const size_t eol = std::min(text.find('\n', i), text.size());
        if (c == '%' || (c == '#' && line_start)) {
            const std::string_view rest = str_trim(text.substr(i, eol - i), " \t\r");
            if (line_start && (rest == "%{" || rest == "#{")) {  // (a block comment: to its own closing line)
                int deep = 1;
                size_t at = eol;
                while (deep > 0 && at < text.size()) {
                    ++line;
                    const size_t next = std::min(text.find('\n', at + 1), text.size());
                    const std::string_view l = str_trim(text.substr(at + 1, next - at - 1), " \t\r");
                    if (l == "%{" || l == "#{") ++deep;
                    if (l == "%}" || l == "#}") --deep;
                    at = next;
                }
                i = at;
                continue;
            }
            i = eol;
            continue;
        }
        if (text.substr(i, 3) == "...") {  // (the line goes on in the next)
            i = std::min(eol + 1, text.size());
            ++line, spaced = true;
            continue;
        }
        line_start = false;
        if (letter(c)) {
            size_t e = i + 1;
            while (e < text.size() && word(text[e])) ++e;
            out.push_back({Token::kName, text.substr(i, e - i), line, spaced});
            i = e;
        } else if (c >= '0' && c <= '9') {
            size_t e = i + 1;
            while (e < text.size() && (word(text[e]) || (text[e] == '.' && e + 1 < text.size() && text[e + 1] >= '0' && text[e + 1] <= '9') ||
                                       ((text[e] == '-' || text[e] == '+') && (text[e - 1] == 'e' || text[e - 1] == 'E'))))
                ++e;
            out.push_back({Token::kNumber, text.substr(i, e - i), line, spaced});
            i = e;
        } else if (c == '"' || c == '\'') {
            const bool after_value = !out.empty() && (out.back().kind == Token::kName || out.back().kind == Token::kNumber || out.back().s == ")" || out.back().s == "]" ||
                                                      out.back().s == "}" || out.back().s == "'" || out.back().s == ".'");
            if (c == '\'' && after_value && !spaced && !(out.back().kind == Token::kName && among(kKeywords, out.back().s))) {
                out.push_back({Token::kMark, text.substr(i, 1), line, false});
                ++i;
            } else {
                size_t e = i + 1;
                while (e < eol) {
                    if (text[e] == c) {
                        if (e + 1 < eol && text[e + 1] == c) {
                            e += 2;
                            continue;
                        }
                        break;
                    }
                    ++e;
                }
                e = std::min(e + 1, eol);
                out.push_back({c == '"' ? Token::kText : Token::kChars, text.substr(i, e - i), line, spaced});
                i = e;
            }
        } else {
            size_t n = 1;
            for (const std::string_view two : {"==", "~=", "!=", "<=", ">=", "&&", "||", ".*", "./", ".^", ".'"})
                if (text.substr(i, 2) == two) n = 2;
            out.push_back({Token::kMark, text.substr(i, n), line, spaced});
            i += n;
        }
        spaced = false;
    }
    out.push_back({Token::kLine, {}, line, false});
    return out;
}

std::string lines_said(const std::vector<u32>& lines) {
    std::string out = lines.size() == 1 ? "line " : "lines ";
    for (size_t i = 0; i < lines.size() && i < 6; ++i) out += (i ? ", " : "") + std::to_string(lines[i]);
    if (lines.size() > 6) out += " and " + std::to_string(lines.size() - 6) + " more";
    return out;
}

}  // namespace

bool matlab_known(std::string_view name, MatlabKnown* out) {
    const auto it = table().find(name);
    if (it == table().end()) return false;
    *out = it->second;
    return true;
}

std::string_view octave_instead(std::string_view name) { return find(kInstead, name); }
std::string_view matlab_license_feature(std::string_view product) { return find(kFeatures, product); }

std::vector<std::string> matlab_product_names() {
    std::vector<std::string> out;
    for (const Pair& p : kFeatures) out.emplace_back(p.name);
    return out;
}

MatlabCode matlab_code(std::string_view text) {
    MatlabCode out;
    const std::vector<Token> t = tokens(text);
    auto way = [&](u32 line, std::string what, std::string instead) {
        if (out.ways.empty() || out.ways.back().line != line || out.ways.back().what != what) out.ways.push_back({line, std::move(what), std::move(instead)});
    };
    auto is = [&](size_t i, std::string_view s) { return i < t.size() && t[i].s == s && t[i].kind != Token::kText && t[i].kind != Token::kChars; };
    auto starts = [&](size_t i) { return i == 0 || t[i - 1].kind == Token::kLine || is(i - 1, ";") || (is(i - 1, ",")); };
    std::set<std::string, std::less<>> handles;
    int round = 0, square = 0, curly = 0;
    std::string block;             // (in a classdef: the block a line is in)
    bool classdef = false;
    for (size_t i = 0; i < t.size(); ++i) {
        const Token& k = t[i];
        if (k.kind == Token::kLine) {
            round = square = 0;
            continue;
        }
        const bool begins = starts(i) && round == 0 && square == 0 && curly == 0;
        if (k.kind == Token::kMark) {
            if (k.s == "(") ++round;
            if (k.s == ")") --round;
            if (k.s == "[") ++square;
            if (k.s == "]") --square;
            if (k.s == "{") ++curly;
            if (k.s == "}") --curly;
            continue;
        }
        if (k.kind == Token::kText) {
            const bool plus = (i + 1 < t.size() && is(i + 1, "+")) || (i > 0 && is(i - 1, "+"));
            if (plus) way(k.line, "\"a\" + \"b\" joins text in MATLAB; Octave adds the characters' numbers", "[a b], strcat or sprintf");
            else if ((i + 1 < t.size() && (is(i + 1, "==") || is(i + 1, "~="))) || (i > 0 && (is(i - 1, "==") || is(i - 1, "~="))))
                way(k.line, "== compares texts whole in MATLAB; Octave compares each character, and fails where the lengths differ", "strcmp(a, b)");
            else if (square > 0 && curly == 0 && ((i > 0 && (is(i - 1, ",") || is(i - 1, ";")) && i > 1 && t[i - 2].kind == Token::kText) || (i > 0 && t[i - 1].kind == Token::kText)))
                way(k.line, "[\"a\", \"b\"] is an array of texts in MATLAB; Octave joins them into one", "{'a', 'b'}");
            else if (k.s.find('\\') != std::string_view::npos) {
                // (What reads the backslashes itself says the same either way.)
                size_t f = i;
                int deep = 0;
                std::string_view call;
                while (f-- > 0 && t[f].kind != Token::kLine) {
                    if (is(f, ")")) ++deep;
                    if (is(f, "(") && deep-- == 0) {
                        if (f > 0 && t[f - 1].kind == Token::kName) call = t[f - 1].s;
                        break;
                    }
                }
                if (call != "fprintf" && call != "sprintf" && call != "error" && call != "warning" && call != "assert" && call != "printf" && call != "strsplit" && call != "strjoin")
                    way(k.line, "a backslash in \"...\" stays one in MATLAB; Octave reads \\n and the like as the character it names", "'...'");
            }
            continue;
        }
        if (k.kind != Token::kName) continue;
        const bool member = i > 0 && is(i - 1, ".") && !k.spaced;
        // (h.Name of a graphics handle's.)
        if (!member && i + 2 < t.size() && is(i + 1, ".") && !t[i + 1].spaced && t[i + 2].kind == Token::kName && handles.contains(k.s))
            way(k.line, std::string(k.s) + "." + std::string(t[i + 2].s) + ": a figure's parts are objects in MATLAB, numbers in Octave", "get(" + std::string(k.s) + ", '" + std::string(t[i + 2].s) + "') and set");
        if (member) continue;
        if (among(kKeywords, k.s)) {
            if (k.s == "classdef") classdef = true;
            if (k.s == "function") {  // (its name, what it gives back and takes)
                size_t e = i + 1;
                while (e < t.size() && t[e].kind != Token::kLine && !is(e, ")")) ++e;
                for (size_t j = i + 1; j < e; ++j)
                    if (t[j].kind == Token::kName) out.makes.emplace(t[j].s);
                i = e - 1;
                block.clear();
            } else if (k.s == "for" || k.s == "parfor") {
                for (size_t j = i + 1; j < t.size() && j <= i + 2; ++j)
                    if (t[j].kind == Token::kName) out.makes.emplace(t[j].s);
            } else if (k.s == "global" || k.s == "persistent" || k.s == "catch") {
                for (size_t j = i + 1; j < t.size() && t[j].kind == Token::kName && t[j].line == k.line; ++j) out.makes.emplace(t[j].s);
            } else if (k.s == "end" && begins) {
                block.clear();
            }
            continue;
        }
        const bool alone = i + 1 < t.size() && t[i + 1].kind == Token::kLine;
        if (begins && k.s == "arguments" && (alone || is(i + 1, "("))) {
            way(k.line, "an arguments block: Octave reads it and checks nothing, and a default value may not be given", "nargin, inputParser or validateattributes");
            block = "arguments";
            continue;
        }
        if (classdef && begins && (k.s == "properties" || k.s == "methods" || k.s == "events" || k.s == "enumeration") && (alone || is(i + 1, "("))) {
            block = k.s;
            if (k.s == "enumeration") way(k.line, "an enumeration block: Octave stops at it with a syntax error", "constant properties");
            continue;
        }
        if (block == "arguments" || (block == "properties" && begins)) {  // (each line an argument's or a property's: its name, size, class, checks, default)
            out.makes.emplace(k.s);
            size_t e = i + 1;
            while (e < t.size() && t[e].kind != Token::kLine && !is(e, "=") && !is(e, ";")) ++e;
            if (block == "properties" && e > i + 1) way(k.line, "a property's size, class or check: Octave checks nothing", "a set.NAME method");
            i = e - 1;
            continue;
        }
        // Assigned to: x = ..., x(1) = ..., x.a = ..., [a, b] = ...
        size_t e = i + 1;
        int deep = 0;
        if (begins || square > 0) {
            if (begins) {
                while (e < t.size() && t[e].kind != Token::kLine) {
                    if (is(e, "(") || is(e, "{")) ++deep;
                    else if (is(e, ")") || is(e, "}")) --deep;
                    else if (deep == 0 && !is(e, ".") && !(t[e].kind == Token::kName && is(e - 1, "."))) break;
                    ++e;
                }
                if (is(e, "=")) {
                    out.makes.emplace(k.s);
                    if (e == i + 1 && e + 1 < t.size() && t[e + 1].kind == Token::kName && among(kHandles, t[e + 1].s) && !(e + 2 < t.size() && is(e + 2, "."))) handles.emplace(k.s);
                    continue;
                }
            } else {
                while (e < t.size() && t[e].kind != Token::kLine && !is(e, "]")) ++e;
                size_t open = i;
                while (open > 0 && !is(open, "[")) --open;
                if (is(e + 1, "=") && starts(open)) {
                    out.makes.emplace(k.s);
                    continue;
                }
            }
        }
        // @(x, y) ...: its arguments; @name: a function used.
        if (i > 1 && round > 0) {
            size_t open = i;
            while (open > 0 && !is(open, "(") && t[open].kind != Token::kLine) --open;
            if (is(open, "(") && open > 0 && is(open - 1, "@")) {
                out.makes.emplace(k.s);
                continue;
            }
        }
        // (f(Name=value): an argument's name, not one used.)
        if (round > 0 && is(i + 1, "=")) continue;
        std::string name(k.s);
        if (name == "matlab" && i + 2 < t.size() && is(i + 1, ".")) {
            if (t[i + 2].s == "lang" || t[i + 2].s == "net") continue;
            name += "." + std::string(t[i + 2].s);
        }
        std::vector<u32>& at = out.uses[name];
        if (at.empty() || at.back() != k.line) at.push_back(k.line);
    }
    for (const std::string& m : out.makes) out.uses.erase(m);
    return out;
}

std::vector<std::string> octave_names(const MatlabCode& code, const std::function<bool(const std::string&)>& ours) {
    std::vector<std::string> out;
    for (const auto& [name, lines] : code.uses)
        if (!ours || !ours(name)) out.push_back(name);
    return out;
}

std::string octave_ask(const std::vector<std::string>& names) {
    std::string list;
    for (const std::string& n : names)
        if (std::ranges::all_of(n, word) && list.size() < 60000) list += (list.empty() ? "'" : ",'") + n + "'";
    // (exist says 0 for a name it has not; __unimplemented__ then says which package has it, if it knows.)
    return "disp(['blit-octave ' version()]); for blit_n = {" + list +
           "}, if exist(blit_n{1}) == 0 && ~iskeyword(blit_n{1}), blit_s = ''; try, blit_s = __unimplemented__(blit_n{1}); catch, end; "
           "printf('blit-lacks %s %s\\n', blit_n{1}, strrep(blit_s, \"\\n\", ' ')); end, end; disp('blit-end')";
}

bool octave_answer(std::string_view said, std::map<std::string, std::string, std::less<>>* missing) {
    bool begun = false, ended = false;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        std::string_view l = str_trim(said.substr(at, nl - at), " \t\r");
        at = nl + 1;
        if (l.starts_with("blit-octave ")) begun = true;
        if (l == "blit-end") ended = true;
        if (!l.starts_with("blit-lacks ")) continue;
        l.remove_prefix(11);
        const size_t sp = std::min(l.find(' '), l.size());
        const std::string name(l.substr(0, sp));
        std::string package;
        const std::string_view why = l.substr(sp);
        if (why.find("not loaded") != std::string_view::npos) continue;  // (installed: blit loads it, blit_prepare)
        if (const size_t in = why.find("belongs to the "); in != std::string_view::npos) {
            size_t a = in + 15;
            while (a < why.size() && !letter(why[a])) ++a;  // (its quotes)
            size_t b = a;
            while (b < why.size() && (word(why[b]) || why[b] == '-')) ++b;
            package = std::string(why.substr(a, b - a));
        }
        missing->emplace(name, package);
    }
    return begun && ended;
}

std::vector<OctaveLack> octave_lacks(const MatlabCode& code, const std::string& file, const std::function<bool(const std::string&)>& ours,
                                     const std::map<std::string, std::string, std::less<>>* answer) {
    std::vector<OctaveLack> out;
    for (const auto& [name, lines] : code.uses) {
        if (ours && ours(name)) continue;
        OctaveLack l;
        l.file = file, l.name = name, l.lines = lines;
        MatlabKnown known;
        const bool in_table = matlab_known(name, &known);
        if (in_table) l.product = known.product, l.package = known.package;
        else if (name.starts_with("matlab.")) l.product = "MATLAB";
        if (answer && !name.starts_with("matlab.")) {
            const auto it = answer->find(name);
            if (it == answer->end()) continue;
            if (!it->second.empty()) l.package = it->second;
            // (A name neither of them knows: a file or a variable of the user's from elsewhere, said as such.)
            if (!in_table && it->second.empty()) l.what = "not found: a file or a variable from elsewhere, or a function blit does not know";
        } else if ((!in_table && l.product.empty()) || l.package == "core") {
            continue;
        }
        if (l.package == "core") l.package.clear();
        l.instead = octave_instead(name);
        out.push_back(std::move(l));
    }
    for (const MatlabCode::Way& w : code.ways) {
        const auto same = std::ranges::find_if(out, [&](const OctaveLack& l) { return l.name.empty() && l.what == w.what; });
        if (same != out.end()) same->lines.push_back(w.line);
        else out.push_back({file, {}, {w.line}, {}, {}, w.what, w.instead});
    }
    return out;
}

std::string octave_lacks_line(const std::vector<OctaveLack>& lacks) {
    if (lacks.empty()) return {};
    std::string names;
    size_t said = 0, ways = 0, more = 0;
    for (const OctaveLack& l : lacks) {
        if (l.name.empty()) {
            ++ways;
            continue;
        }
        if (said == 3) {
            ++more;
            continue;
        }
        names += (said++ ? ", " : "") + l.name + " (" + lines_said(l.lines) + (l.package.empty() ? "" : ", its " + l.package + " package") + ")";
    }
    std::string out;
    if (said) out = "Octave lacks " + names + (more ? " and " + std::to_string(more) + " more" : "");
    if (ways) out += (said ? "; " : "Octave reads ") + std::to_string(ways) + (ways == 1 ? " thing" : " things") + (said ? " it reads" : "") + " otherwise than MATLAB";
    return out;
}

std::string octave_lacks_page(const std::vector<OctaveLack>& lacks) {
    if (lacks.empty()) return "Nothing: every function it calls is Octave's too, and nothing it writes means something else there.\n";
    std::string out;
    auto cell = [](std::string_view s) {
        std::string c;
        for (const char ch : s) c += ch == '|' ? std::string("\\|") : std::string(1, ch);
        return c;
    };
    // (What to write instead: words with code among them, so said as it is.)
    auto plain = [&](std::string_view s) {
        std::string c;
        for (const char ch : cell(s)) c += (std::string_view("*_[]<`").find(ch) != std::string_view::npos ? "\\" : "") + std::string(1, ch);
        return c;
    };
    bool files = false;
    for (const OctaveLack& l : lacks) files |= l.file != lacks.front().file;
    auto where = [&](const OctaveLack& l) { return (files ? l.file + ", " : std::string()) + lines_said(l.lines); };
    if (std::ranges::any_of(lacks, [](const OctaveLack& l) { return !l.name.empty(); })) {
        out += "| Function | Where | Whose | In Octave |\n| --- | --- | --- | --- |\n";
        for (const OctaveLack& l : lacks) {
            if (l.name.empty()) continue;
            std::string has = !l.package.empty() ? "its " + l.package + " package: `pkg install -forge " + l.package + "`" + (l.instead.empty() ? "" : "; or " + plain(l.instead))
                              : !l.what.empty()  ? cell(l.what)
                              : l.instead.empty() ? std::string("not there")
                                                  : "not there; instead, " + plain(l.instead);
            out += "| `" + l.name + "` | " + cell(where(l)) + " | " + (l.product.empty() ? "" : l.product) + " | " + has + " |\n";
        }
        out += "\n";
    }
    if (std::ranges::any_of(lacks, [](const OctaveLack& l) { return l.name.empty(); })) {
        out += "| Written | Where | In its place |\n| --- | --- | --- |\n";
        for (const OctaveLack& l : lacks)
            if (l.name.empty()) out += "| " + cell(l.what) + " | " + cell(where(l)) + " | " + plain(l.instead) + " |\n";
        out += "\n";
    }
    return out;
}

}  // namespace blit
