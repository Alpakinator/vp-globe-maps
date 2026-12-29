local o={}
local function census(tag)
  local v,rev,vis,own,yl,un,ar,lake,res,imp=0,0,0,0,0,0,0,0,0,0
  local real,rrev,ryl=0,0,0
  local revT={}
  for i=0,Map.GetNumPlots()-1 do local p=Map.GetPlotByIndex(i)
    local void=Map.IsVoidPlot(p:GetX(),p:GetY())
    local y=0 for k=0,5 do y=y+p:CalculateYield(k,true)+p:GetYield(k)+p:CalculateYield(k,false) end
    if void then v=v+1
      for t=0,GameDefines.MAX_TEAMS-1 do if p:IsRevealed(t,false) then rev=rev+1 end if p:IsVisible(t,false) then vis=vis+1 end end
      if p:GetOwner()~=-1 then own=own+1 end if y~=0 then yl=yl+1 end un=un+p:GetNumUnits()
      if p:GetArea()~=-1 or p:GetLandmass()~=-1 or false then ar=ar+1 end
      if p:IsLake() then lake=lake+1 end if p:GetResourceType(-1)~=-1 then res=res+1 end if p:GetImprovementType()~=-1 then imp=imp+1 end
    else real=real+1 if p:IsRevealed(0,false) then rrev=rrev+1 end if y~=0 then ryl=ryl+1 end end
  end
  o[#o+1]=string.format("%s: turn %d VOID %d revealed(team-plots) %d visible %d owned %d yields %d units %d inArea/landmass %d lake %d res %d impr %d | REAL %d revealed by team0 %d withYields %d | areas %d landPlots %d score0 %d",tag,Game.GetGameTurn(),v,rev,vis,own,yl,un,ar,lake,res,imp,real,rrev,ryl,Map.GetNumAreas(),Map.GetLandPlots(),Players[0]:GetScore())
end
census("start")
for t=0,GameDefines.MAX_MAJOR_CIVS-1 do if Teams[t]:IsAlive() then for tech in GameInfo.Technologies() do Teams[t]:SetHasTech(tech.ID,true,0,false,false) end end end
census("all techs")
for i=0,Map.GetNumPlots()-1 do local p=Map.GetPlotByIndex(i) for t=0,1 do p:SetRevealed(t,true) p:ChangeVisibilityCount(t,1,-1,true,true) end end
census("scripted reveal")
return {t=table.concat(o,"\n")}
