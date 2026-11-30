function B = yig_B_of_f(f, P)
%YIG_B_OF_F  Inverse of yig_f_of_B: gap field [T] for a centre frequency f [Hz].
if P.yig.curve == 2
    h = f/P.yig.gamma;
    B = ((-P.yig.Meff + sqrt(P.yig.Meff^2 + 4*h.^2))/2 - P.yig.B0)/P.yig.Bscale;
else
    B = (f - P.yig.f_anis)/P.yig.gamma;
end
end
